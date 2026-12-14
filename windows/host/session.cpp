#include "session.h"
#include "identity.h"
#include "privacy_screen.h"
#include "protocol.h"
#include "server.h"
#include "streams.h"
#include "trust.h"
#include "diagnostics.h"
#include "cursor/pointer.h"
#include "input/desktop_input.h"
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
    bool online_ = false, linked_ = false, encrypted_ = false;
    std::string device_key_;
    bool hello_seen_ = false;
    std::unique_ptr<DeviceChallenge> device_challenge_;
    bool device_proof_ = false;
    Clock::time_point deadline_ = Clock::now() + 25s;
    MiniRtcParams params_{};
    MiniRtcPeerPtr* peer_ = nullptr;
    std::atomic_bool privacy_escaped_{false};
    std::unique_ptr<PrivacyScreen> privacy_;
    std::unique_ptr<Screen> screen_;
    std::unique_ptr<DesktopInput> input_;
    std::unique_ptr<Pointer> pointer_;
    SessionDiagnostics diagnostics_;

public:
    Call(Room& room, const ServerProfile& profile)
        : room_(room), view_(room.snapshot()), profile_(profile),
          store_(app_directory(), profile_.endpoint),
          devices_(app_directory(), profile_.endpoint) {}
    ~Call() {
        // Restore physical display, stop frames, and release input before tearing down RTC.
        privacy_.reset();
        input_.reset();
        screen_.reset();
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
        // Drain diagnostics on a tight cadence to align with FramePump's 1 s report.
        auto diagnostics_due = refresh + 50ms;
        while (!room_.stopped()) {
            auto now = Clock::now();
            if (now >= deadline_) return timeout();
            if (now >= diagnostics_due) {
                diagnostics_.write_second();
                diagnostics_due = now + 50ms;
            }
            if (privacy_escaped_.exchange(false) && view_.phase == Phase::active && !room_.stopped()) {
                control(privacy_screen_state(false, true));
            }
            if (input_ && now >= refresh) {
                input_->refresh();
                pointer_->poll([this](auto channel, auto bytes) { return send(channel, bytes); });
                refresh = now + 16ms;
            }
            Event e;
            auto until = std::min(input_ ? refresh : std::min(deadline_, now + 1h),
                                  diagnostics_due);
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
        room_.bind(params_);
        peer_ = MiniRtcCreatePeerWithVideoCodec(&params_, nullptr, MiniRtcVideoCodec::H265);
        return peer_ && register_streams(peer_) && MiniRtcInit(peer_) == 0;
    }

    void timeout() {
        if (view_.phase == Phase::request) room_.finish(L"连接请求已超时");
        else if (!online_) room_.finish(L"登录超时，请检查服务器和网络。", true);
        else room_.finish(L"未能确认平板的加密连接，请重试。", true);
    }

    bool send(std::string_view stream, std::string_view data) {
        if (room_.stopped() || !encrypted_) return false;
        // Stream names are literals from streams.h or Pointer::poll.
        return MiniRtcSendReliableDataFrameToPeer(peer_, data.data(), data.size(), stream.data(),
                                                  remote_.data(), remote_.size()) == 0;
    }

    void control(const Packet& packet) {
        if (!send(control_stream, packet.dump()))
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
            diagnostics_.network(e.mode, e.video_bitrate_bps, e.video_rtp_packets,
                                e.rtt_ms, e.video_encoder);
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
            diagnostics_.capture(sample);
        };
        try {
            privacy_ = std::make_unique<PrivacyScreen>([this] { privacy_escaped_.store(true); });
            screen_ = std::make_unique<Screen>(view_.fps, submit, failed, report);
            auto bounds = screen_->bounds();
            input_ = std::make_unique<DesktopInput>(bounds);
            pointer_ = std::make_unique<Pointer>(bounds);
            view_.phase = Phase::active;
            room_.publish(view_);
            control(host_info(bounds, input_->touch_supported()));
        } catch (...) { failed(); }
    }

    void dispatch(const Event& e) {
        auto data = parse(e.data);
        if (!data.is_object() || room_.stopped()) return;
        if (e.channel != control_stream) {
            if (e.channel == "mouse" && data.contains("type") && data.at("type") == 0)
                pointer_->remote_motion();
            input_->receive(e.channel, data);
            return;
        }
        if (auto requested = read_privacy_screen(data)) {
            const bool accepted = privacy_ && privacy_->set_enabled(*requested);
            control(privacy_screen_state(privacy_ && privacy_->active(), accepted));
            return;
        }
        auto settings = read_settings(data);
        if (!settings) return;
        bool applied = MiniRtcUpdateVideoSettings(peer_, remote_.data(), remote_.size(),
            static_cast<MiniRtcVideoQuality>(settings->quality), settings->encoder_fps,
            static_cast<MiniRtcVideoDegradationPreference>(settings->preference)) == 0;
        if (applied) {
            screen_->set_fps(settings->capture_fps);
            view_.fps = settings->capture_fps;
            room_.publish(view_);
        }
        control(settings->reply(applied));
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
    case Action::start:
        break;
    }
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
