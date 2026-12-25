#include "session.h"
#include "file_transfer.h"
#include "identity.h"
#include "network_guard.h"
#include "power_control.h"
#include "privacy_screen.h"
#include "protocol.h"
#include "server.h"
#include "streams.h"
#include "trust.h"
#include "diagnostics.h"
#include "cursor/pointer.h"
#include "input/desktop_input.h"
#include "media/audio_capture.h"
#include "media/screen.h"
#include <algorithm>
#include <atomic>
#include <objbase.h>
#include <cstring>
#include <memory>

namespace sailframe {
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

Packet parse(std::string_view data) {
    // All viewer messages are shallow, including arrays of touch contacts.
    auto limit_depth = [](int depth, Packet::parse_event_t, Packet&) {
        if (depth > 8) throw std::length_error("Nested control message");
        return true;
    };
    try {
        return Packet::parse(data, limit_depth, false);
    } catch (const std::length_error&) {
        return {};
    }
}

class Call {
    Room& room_;
    View view_;
    ServerProfile profile_;
    IdentityStore store_;
    DeviceTrustStore devices_;
    std::string login_, local_, remote_, hello_;
    bool online_ = false, linked_ = false;
    std::atomic_bool encrypted_{false}; // Also read by the audio capture callback.
    std::string device_key_;
    bool hello_seen_ = false;
    std::unique_ptr<DeviceChallenge> device_challenge_;
    bool device_proof_ = false;
    Clock::time_point deadline_ = Clock::now() + 25s;
    MiniRtcParams params_{};
    MiniRtcPeerPtr* peer_ = nullptr;
    std::atomic_bool privacy_escaped_{false};
    std::atomic_bool capture_busy_{false};
    int latest_rtt_ms_ = -1;
    std::unique_ptr<WlanScanGuard> wlan_guard_;
    std::unique_ptr<AwakeGuard> awake_guard_;
    std::unique_ptr<PrivacyScreen> privacy_;
    std::unique_ptr<media::AudioCapture> audio_;
    std::unique_ptr<Screen> screen_;
    std::optional<VideoSettings> video_;
    std::unique_ptr<DesktopInput> input_;
    std::unique_ptr<Pointer> pointer_;
    std::unique_ptr<FileTransfer> files_;
    SessionDiagnostics diagnostics_;

public:
    Call(Room& room, const ServerProfile& profile)
        : room_(room), view_(room.snapshot()), profile_(profile),
          store_(app_directory(), profile_.endpoint),
          devices_(app_directory(), profile_.endpoint) {}
    ~Call() {
        // Restore physical display, audio state, stop frames, and release input before tearing down RTC.
        files_.reset();
        privacy_.reset();
        if (audio_) diagnostics_.audio_capture(audio_->take_stats());
        audio_.reset();
        input_.reset();
        screen_.reset();
        awake_guard_.reset();
        wlan_guard_.reset();
        diagnostics_.write_second();
        if (peer_) {
            if (!local_.empty() && !remote_.empty())
                MiniRtcDisconnectPeerConnection(peer_, local_.c_str(), remote_.c_str());
            MiniRtcDestroyPeer(&peer_);
        }
        SecureZeroMemory(login_.data(), login_.size());
    }

    void run() {
        if (!has_trusted_root(profile_))
            return room_.finish(L"Windows 未安装匹配的服务器根证书，或证书已过期。", true);
        try {
            login_ = store_.load();
        } catch (...) {
            return room_.finish(L"无法读取本机身份。请使用原 Windows 账户，并检查本机存储。", true);
        }
        if (room_.stopped()) return;
        if (!connect()) return room_.finish(L"连接引擎初始化失败。", true);

        auto refresh = Clock::now();
        while (!room_.stopped()) {
            auto now = Clock::now();
            if (now >= deadline_) return timeout();
            if (privacy_escaped_.exchange(false) && view_.phase == Phase::active && !room_.stopped()) {
                control(privacy_screen_state(false, true));
            }
            if (input_ && now >= refresh) {
                input_->refresh();
                if (screen_) pointer_->set_embedded_in_video(screen_->cursor_embedded());
                pointer_->poll([this](auto channel, auto bytes) { return send_result(channel, bytes) == 0; });
                refresh = now + 16ms;
                if (audio_) diagnostics_.audio_capture(audio_->take_stats());
                diagnostics_.write_second();
            }
            if (files_ && files_->has_active_send()) {
                files_->set_media_pressure(capture_busy_.load(std::memory_order_relaxed), latest_rtt_ms_);
                files_->pump_send();
            }
            Event e;
            auto until = input_ ? refresh : std::min(deadline_, now + 1h);
            if (files_ && files_->has_active_send()) {
                until = std::min(until, now + 2ms);
            }
            if (room_.next(e, until) && !room_.stopped()) {
                if (Clock::now() >= deadline_) return timeout();
                handle(e);
            }
        }
    }

private:
    bool connect() {
        const auto host_size = profile_.host.size() + 1;
        if (host_size > sizeof(params_.signal_server_ip)) return false;
        std::memcpy(params_.signal_server_ip, profile_.host.c_str(), host_size);
        params_.signal_server_port = profile_.port;
        params_.user_id = login_.c_str();
        params_.enable_srtp = true;
        params_.turn_mode = MiniRtcTurnAutoUdpTcp;
        params_.hardware_acceleration = true;
        params_.video_content_type = MiniRtcVideoContentType::ScreenContent;
        params_.video_quality = MiniRtcVideoQualityHigh;
        params_.video_frame_rate = 60;
        // Start balanced to preserve native desktop sharpness alongside responsive
        // frame pacing; the controller updates preference from saved settings.
        params_.video_degradation_preference = MiniRtcVideoDegradationPreference::Balanced;
        params_.disable_receiver_padding_probing = true;
        params_.direct_start_bitrate_bps = 8'000'000;
        params_.relay_start_bitrate_bps = 3'000'000;
        room_.bind(params_);
        peer_ = MiniRtcCreatePeerWithVideoCodec(&params_, nullptr, MiniRtcVideoCodec::H265);
        return peer_ && register_streams(peer_) && MiniRtcInit(peer_) == 0;
    }

    void timeout() {
        if (view_.phase == Phase::request) room_.finish(L"连接请求已超时");
        else if (!online_) room_.finish(L"登录超时，请检查服务器和网络。", true);
        else room_.finish(L"未能确认平板的加密连接，请重试。", true);
    }

    int send_result(std::string_view stream, std::string_view data) {
        if (room_.stopped() || !encrypted_) return -1;
        // Stream names are literals from streams.h or Pointer::poll.
        return MiniRtcSendReliableDataFrameToPeer(peer_, data.data(), data.size(), stream.data(),
                                                  remote_.data(), remote_.size());
    }

    void control(const Packet& packet, bool retryable_video_reply = false) {
        const int result = send_result(control_stream, packet.dump());
        // IceTransport can return -2 while the selected path is unavailable.
        // Only ordered video replies can be recovered by the tablet's retry.
        // Room still ends the session on disconnect or loss of encryption.
        if (result == 0 || (retryable_video_reply && result == -2)) return;
        room_.finish(L"控制通道不可用，请重新连接。", true);
    }

    void registration(const Event& e) {
        // A returning server may omit the secret instead of reissuing it.
        const auto& identity = e.data == e.remote ? login_ : e.data;
        if (!valid_identity(identity) || identity.compare(0, 9, e.remote) != 0 ||
            (!login_.empty() && login_.compare(0, 9, e.remote) != 0))
            return room_.finish(L"服务器未返回有效的本机身份。已保留原记录。", true);
        if (identity != login_) {
            try { store_.save(identity); }
            catch (...) { return room_.finish(L"无法加密保存本机身份，请检查存储空间。", true); }
        }
        local_ = e.remote;
        view_.id = wide(local_);
        view_.password = wide(std::string_view(identity).substr(10));
    }

    void handle(const Event& e) {
        switch (e.kind) {
        case Event::login:
            registration(e);
            break;
        case Event::online: {
            online_ = true;
            constexpr char info[] = R"({"type":"client_info","platform":"windows","version":"sailframe"})";
            MiniRtcSendSignalMessage(peer_, info, sizeof(info) - 1);
            break;
        }
        case Event::link:
            if (remote_.empty()) remote_ = e.remote;
            linked_ = true;
            break;
        case Event::path:
            if (remote_.empty()) remote_ = e.remote;
            encrypted_ = e.encrypted;
            if (e.mode == MiniRtcTraversalP2P) {
                switch (e.direct_tier) {
                case DirectRouteTier::Lan: view_.route = L"局域网"; break;
                case DirectRouteTier::WanP2p: view_.route = L"P2P"; break;
                default: view_.route = L"直连"; break;
                }
            }
            if (e.mode == MiniRtcTraversalRelay) view_.route = L"中继";
            view_.rtt = e.rtt;
            latest_rtt_ms_ = e.rtt_ms;
            diagnostics_.network(e.mode, e.video_bitrate_bps, e.video_rtp_packets,
                                e.rtt_ms, e.video_encoder, e.direct_tier);
            diagnostics_.audio_network(e.audio_bitrate_bps, e.audio_rtp_packets);
            if (view_.phase == Phase::active) room_.publish(view_);
            break;
        case Event::packet:
            if (!remote_.empty() && remote_ != e.remote) return;
            if (view_.phase == Phase::active) return dispatch(e);
            if (e.channel == control_stream) {
                auto message = parse(e.data);
                if (tablet_hello(message)) {
                    const auto advertised = tablet_device_key(message);
                    const std::string current = advertised ? *advertised : std::string{};
                    if (hello_seen_ && current != device_key_)
                        return room_.finish(L"平板可信身份在连接中发生变化，请重新连接。", true);
                    hello_seen_ = true;
                    hello_ = e.remote;
                    if (advertised) {
                        if (advertised->empty() || !valid_device_key(*advertised))
                            return room_.finish(L"平板可信身份无效，请更新应用后重试。", true);
                        device_key_ = current;
                    }
                } else if (auto proof = read_device_proof(message)) {
                    if (!device_challenge_ || !device_challenge_->verify(
                            proof->nonce, proof->key, proof->signature))
                        return room_.finish(L"平板可信身份验证失败，请重新连接。", true);
                    device_proof_ = true;
                }
            }
            break;
        case Event::allow:
            if (view_.phase == Phase::request && remote_ == e.remote && verified()) {
                if (!device_key_.empty() && device_proof_) {
                    try { devices_.remember(local_, device_key_, remote_); }
                    catch (...) {
                        return room_.finish(L"无法保存平板信任记录；本次连接未开启。", true);
                    }
                }
                activate();
            }
            return;
        case Event::send_files:
            if (view_.phase == Phase::active && files_) {
                for (const auto& path : e.files) files_->enqueue_send(path);
                files_->pump_send();
            }
            return;
        }

        if (room_.stopped() || !online_ || local_.empty()) return;
        if (view_.phase == Phase::starting) {
            deadline_ = Clock::time_point::max();
            view_.phase = Phase::waiting;
            room_.publish(view_);
        }
        if (view_.phase != Phase::waiting || remote_.empty()) return;
        if (!verified()) {
            deadline_ = std::min(deadline_, Clock::now() + 12s);
            return;
        }
        // Password and transport authentication alone never starts screen sharing.
        if (!device_key_.empty()) {
            if (!device_challenge_) {
                try {
                    device_challenge_ = std::make_unique<DeviceChallenge>(local_, remote_, device_key_);
                    control(device_challenge(local_, remote_, device_challenge_->nonce(), device_key_));
                } catch (...) {
                    return room_.finish(L"无法验证平板可信身份，请重新连接。", true);
                }
                deadline_ = Clock::now() + 15s;
                return;
            }
            if (!device_proof_) return;
            bool remembered = false;
            try { remembered = devices_.contains(local_, device_key_); }
            catch (...) { return room_.finish(L"无法读取可信设备记录，请在电脑上清除后重试。", true); }
            if (remembered) {
                activate();
                return;
            }
        }
        deadline_ = Clock::now() + 30s;
        view_.password.clear();
        view_.remote = wide(remote_.substr(2));
        control({{"type", "sailframe_approval_pending"}});
        view_.trustable = !device_key_.empty() && device_proof_;
        view_.phase = Phase::request;
        room_.publish(view_);
    }

    bool verified() const {
        return online_ && linked_ && encrypted_ && !remote_.empty() && hello_ == remote_;
    }

    void activate() {
        if (room_.stopped()) return;
        deadline_ = Clock::time_point::max();
        if (!view_.password.empty()) {
            SecureZeroMemory(view_.password.data(), view_.password.size() * sizeof(wchar_t));
            view_.password.clear();
        }
        if (view_.remote.empty() && remote_.size() > 2)
            view_.remote = wide(remote_.substr(2));
        view_.fps = 60;
        auto submit = [this](MiniRtcVideoFrame frame) {
            if (room_.stopped()) return;
            auto timestamp = MiniRtcGetSystemTimeMicros(peer_);
            if (timestamp > 0) frame.captured_timestamp = timestamp;
            const auto paced = diagnostics_.paced_video();
            const auto started = Clock::now();
            const int result = MiniRtcSendVideoFrameToPeer(peer_, &frame, display_stream,
                                                           remote_.data(), remote_.size());
            const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                Clock::now() - started).count();
            diagnostics_.send_result(result, elapsed > 0 ? static_cast<std::uint64_t>(elapsed) : 0);
            if (result != 0)
                room_.finish(L"无法发送主屏幕画面。", true);
        };
        auto failed = [this] { room_.finish(L"无法采集主屏幕。请解锁电脑并检查显示器。", true); };
        auto report = [this](const Screen::CaptureReport& sample) {
            capture_busy_.store(sample.dxgi_new_fps >= 12.0 || sample.busy_slots > 0,
                                std::memory_order_relaxed);
            diagnostics_.capture(sample);
        };
        try {
            wlan_guard_ = std::make_unique<WlanScanGuard>();
            awake_guard_ = std::make_unique<AwakeGuard>();
            auto submit_audio = [this](const MiniRtcAudioFrame& frame) {
                if (room_.stopped() || !encrypted_) return;
                const int rc = MiniRtcSendAudioFrameToPeer(peer_, &frame, audio_stream,
                                                           remote_.data(), remote_.size());
                diagnostics_.audio_send_result(rc);
            };
            audio_ = std::make_unique<media::AudioCapture>(submit_audio);
            privacy_ = std::make_unique<PrivacyScreen>([this] { privacy_escaped_.store(true); });
            files_ = std::make_unique<FileTransfer>(
                default_downloads_dir(),
                [this](const char* stream, std::string_view data) {
                    return send_result(stream, data);
                },
                [this](const std::wstring& title, const std::wstring& body) {
                    ++view_.notice_seq;
                    view_.notice_title = title;
                    view_.notice_body = body;
                    room_.publish(view_);
                });
            screen_ = std::make_unique<Screen>(view_.fps, submit, failed, report);
            auto bounds = screen_->bounds();
            input_ = std::make_unique<DesktopInput>(bounds);
            pointer_ = std::make_unique<Pointer>(bounds);
            const bool limit_set = MiniRtcUpdateVideoBitrateLimit(peer_, remote_.data(), remote_.size(),
                bitrate_limit_for_quality(MiniRtcVideoQualityHigh)) == 0;
            video_.emplace(VideoRequest{static_cast<int>(params_.video_quality),
                static_cast<int>(params_.video_frame_rate), view_.fps,
                static_cast<int>(params_.video_degradation_preference), 0}, limit_set);
            view_.phase = Phase::active;
            room_.publish(view_);
            control(host_info(bounds, input_->touch_supported(), collect_physical_macs()));
            control(audio_state(audio_->streaming(), audio_->host_muted(), true));
        } catch (...) { failed(); }
    }

    void dispatch(const Event& e) {
        if (e.channel == file_stream) {
            if (files_ && !room_.stopped()) files_->on_data(e.data);
            return;
        }
        if (e.channel == file_feedback_stream) {
            if (files_ && !room_.stopped()) files_->on_feedback(e.data);
            return;
        }
        auto data = parse(e.data);
        if (!data.is_object() || room_.stopped()) return;
        if (e.channel != control_stream) {
            const bool is_mouse = (e.channel == "mouse" || e.channel == mouse_move_stream);
            if (is_mouse && data.contains("type") && data.at("type") == 0)
                pointer_->remote_motion();
            input_->receive(is_mouse ? "mouse" : e.channel, data);
            return;
        }
        if (auto audio_req = read_audio_control(data)) {
            if (audio_) {
                audio_->set_streaming(audio_req->audio_enabled);
                audio_->set_host_muted(audio_req->host_muted);
            }
            MiniRtcSetAudioSendPaused(peer_, remote_.data(), remote_.size(),
                                      !audio_req->audio_enabled);
            control(audio_state(audio_ ? audio_->streaming() : audio_req->audio_enabled,
                                audio_ ? audio_->host_muted() : audio_req->host_muted,
                                audio_ != nullptr));
            return;
        }
        if (auto requested = read_privacy_screen(data)) {
            const bool accepted = privacy_ && privacy_->set_enabled(*requested);
            control(privacy_screen_state(privacy_ && privacy_->active(), accepted));
            return;
        }
        if (auto power = read_power_control(data)) {
            if (*power == PowerAction::lock) {
                const bool ok = execute_power_action(*power);
                control(power_state(*power, ok));
            } else {
                control(power_state(*power, true));
                std::this_thread::sleep_for(150ms);
                if (!execute_power_action(*power)) {
                    control(power_state(*power, false));
                }
            }
            return;
        }
        auto settings = read_settings(data);
        if (!settings || !video_) return;
        const auto result = video_->apply(*settings, [this](const VideoRequest& next) {
            return MiniRtcUpdateVideoSettings(peer_, remote_.data(), remote_.size(),
                static_cast<MiniRtcVideoQuality>(next.quality), next.encoder_fps,
                static_cast<MiniRtcVideoDegradationPreference>(next.preference)) == 0;
        }, [this](int quality) {
            return MiniRtcUpdateVideoBitrateLimit(peer_, remote_.data(), remote_.size(),
                                                   bitrate_limit_for_quality(quality)) == 0;
        }, [this](int fps) { return screen_->set_fps(fps); });
        if (result == VideoSettings::Result::unavailable)
            return room_.finish(L"画面设置未能恢复，请重新连接。", true);
        const bool applied = result == VideoSettings::Result::accepted;
        if (applied && view_.fps != settings->capture_fps) {
            view_.fps = settings->capture_fps;
            room_.publish(view_);
        }
        control(settings->reply(applied), settings->ordered);
    }
};
} // namespace

Session::Session(const ServerProfile& profile)
    : profile_(profile), room_(profile_), worker_([this] { run(); }) {}
Session::~Session() {
    room_.finish();
    worker_.join();
}

void Session::act(Action action) {
    switch (action) {
    case Action::accept: room_.accept(); break;
    case Action::reject: room_.finish(L"已拒绝本次连接"); break;
    case Action::stop: room_.finish(); break;
    case Action::session_lock:
    case Action::session_unlock:
    case Action::start:
        break;
    }
}

void Session::send_files(std::vector<std::wstring> paths) {
    room_.queue_send_files(std::move(paths));
}

void Session::run() {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    try {
        Call call(room_, profile_);
        call.run();
    } catch (...) {
        room_.finish(L"会话异常结束，请重新开启。", true);
    }
    if (SUCCEEDED(result)) CoUninitialize();
    room_.closed();
}
} // namespace sailframe
