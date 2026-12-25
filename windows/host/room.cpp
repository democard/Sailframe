#include "room.h"
#include "server.h"
#include "identity.h"
#include "streams.h"
#include <cmath>

namespace sailframe {
namespace {
std::string_view span(const char* text, size_t length) {
    return text ? std::string_view(text, length) : std::string_view{};
}
bool controller(std::string_view id) {
    return id.substr(0, 2) == "C-" && valid_id(id.substr(2));
}

// RTC owns callback buffers and may invoke us concurrently, even during close.
template<class F>
void callback(void* context, F action) noexcept {
    auto& room = *static_cast<Room*>(context);
    if (room.stopped()) return;
    try { action(room); }
    catch (...) { room.finish(L"无法处理连接消息，请重新开启。", true); }
}
} // namespace

Room::Room(const ServerProfile& profile) {
    state_.server = std::wstring(profile.name) + L" · " + wide(profile.endpoint);
    state_.server_id = wide(profile.id);
    state_.phase = Phase::starting;
}

Room::Room(const std::wstring& address) {
    state_.server = address;
    state_.phase = Phase::starting;
}

View Room::snapshot() {
    std::lock_guard lock(mutex_);
    return state_;
}

void Room::publish(const View& state) {
    std::lock_guard lock(mutex_);
    if (!stopped()) state_ = state;
}

void Room::accept() {
    std::lock_guard lock(mutex_);
    if (state_.phase != Phase::request || stopped() || !encrypted_) return;
    pending_.push_front({Event::allow, guest_});
    ready_.notify_one();
}

void Room::queue_send_files(std::vector<std::wstring> paths) {
    if (paths.empty()) return;
    std::lock_guard lock(mutex_);
    if (stopped() || state_.phase != Phase::active) return;
    Event event{Event::send_files};
    event.files = std::move(paths);
    file_pending_.push_back(std::move(event));
    ready_.notify_one();
}

void Room::end_locked(const wchar_t* reason, bool error) {
    if (stopped_.exchange(true)) return;
    failed_ = error;
    state_.phase = Phase::stopping;
    state_.password.clear();
    state_.message = reason;
    ready_.notify_one();
}

void Room::finish(const wchar_t* reason, bool error) {
    std::lock_guard lock(mutex_);
    end_locked(reason, error);
}

void Room::closed() {
    std::lock_guard lock(mutex_);
    pending_.clear();
    file_pending_.clear();
    state_.phase = failed_ ? Phase::error : Phase::idle;
}

void Room::post(Event event) {
    std::lock_guard lock(mutex_);
    if (stopped()) return;
    // Don't replay a backlog of stale button/key events after a stalled peer.
    if (pending_.size() >= 512) return end_locked(L"控制消息积压，请重新连接。", true);
    pending_.push_back(std::move(event));
    ready_.notify_one();
}

bool Room::next(Event& event, Time until) {
    std::unique_lock lock(mutex_);
    ready_.wait_until(lock, until, [this] {
        return stopped() || !pending_.empty() || !file_pending_.empty();
    });
    if (stopped() || (pending_.empty() && file_pending_.empty())) return false;
    auto& queue = !pending_.empty() ? pending_ : file_pending_;
    event = std::move(queue.front());
    queue.pop_front();
    return true;
}

void Room::connection(MiniRtcConnectionStatus status, std::string_view remote) {
    if (!controller(remote)) return;
    {
        std::lock_guard lock(mutex_);
        if (!guest_.empty() && guest_ != remote) return;
        if (status == MiniRtcConnectionConnecting || status == MiniRtcConnectionGathering) {
            // These are ICE progress states, not a new consent request. MiniRTC's
            // ICE state tracker retains a selected pair through restart/recheck
            // transitions, so tearing down here would destroy a viable direct-path
            // upgrade (or the existing path) before its next route/READY report.
            return;
        }
        if (status != MiniRtcConnectionConnected) {
            if (status == MiniRtcConnectionClosed || status == MiniRtcConnectionDisconnected) {
                remote_ended_.store(true);
                end_locked(L"设备已断开连接", false);
            } else
                end_locked(L"未能与设备建立连接，请检查网络。", true);
            return;
        }
        guest_ = remote;
    }
    post({Event::link, std::string(remote)});
}

void Room::network(std::string_view local, std::string_view remote,
                   MiniRtcTraversalMode mode, const MiniRtcNetTrafficStats& stats) {
    // At login only, the second ID is our own public ID, never a controller.
    if (mode == MiniRtcTraversalUnknown && valid_id(remote) && local.size() <= 266) {
        post({Event::login, std::string(remote), {}, std::string(local)});
        return;
    }
    if (!controller(remote)) return;
    {
        std::lock_guard lock(mutex_);
        if (!guest_.empty() && guest_ != remote) return;
        if (!stats.srtp_active) {
            if (encrypted_) end_locked(L"加密连接已中断。", true);
            return;
        }
        guest_ = remote;
        encrypted_ = true;
    }
    const auto ms = stats.rtt_ms;
    int delay = ms >= 0 && ms < 1e7 ? int(std::lround(ms)) : -1;
    Event event{Event::path, std::string(remote), {}, {}, true, mode,
                mode == MiniRtcTraversalP2P
                    ? classify_direct_route(stats.local_endpoint, stats.remote_endpoint)
                    : DirectRouteTier::Generic,
                delay};
    event.rtt_ms = stats.rtt_ms;
    event.video_bitrate_bps = stats.video_outbound_stats.bitrate;
    event.video_rtp_packets = stats.video_outbound_stats.rtp_packet_count;
    event.audio_bitrate_bps = stats.audio_outbound_stats.bitrate;
    event.audio_rtp_packets = stats.audio_outbound_stats.rtp_packet_count;
    const auto encoder_length = strnlen_s(stats.video_encoder, sizeof(stats.video_encoder));
    event.video_encoder.assign(stats.video_encoder, encoder_length);
    post(std::move(event));
}

void Room::receive(std::string_view remote, std::string_view stream, std::string_view data) {
    if (!controller(remote) || data.empty() || data.size() > 100 * 1024) return;
    if (stream == file_stream || stream == file_feedback_stream) {
        if (data.size() > 64 * 1024) return;
        std::lock_guard lock(mutex_);
        if (stopped() || state_.phase != Phase::active) return;
        if (!guest_.empty() && guest_ != remote) return;
        // Keep bulk traffic isolated from control/input so it never drops a session.
        if (file_pending_.size() >= 2048) return;
        file_pending_.push_back({Event::packet, std::string(remote), std::string(stream), std::string(data)});
        ready_.notify_one();
        return;
    }
    if (stream != control_stream && stream != "mouse" &&
        stream != mouse_move_stream && stream != "keyboard") return;
    {
        std::lock_guard lock(mutex_);
        if (!guest_.empty() && guest_ != remote) return;
        // Discard pre-consent input here, not when dequeuing after a click.
        if (state_.phase != Phase::active && stream != control_stream) return;
    }
    post({Event::packet, std::string(remote), std::string(stream), std::string(data)});
}

void Room::signal(MiniRtcSignalStatus status) {
    {
        std::lock_guard lock(mutex_);
        if (state_.phase == Phase::active && encrypted_ &&
            (status == MiniRtcSignalClosed || status == MiniRtcSignalServerClosed ||
             status == MiniRtcSignalFailed)) {
            return;
        }
    }
    switch (status) {
    case MiniRtcSignalConnecting:
    case MiniRtcSignalReconnecting:
    case MiniRtcSignalServerRestarting: break;
    case MiniRtcSignalConnected: post({Event::online}); break;
    case MiniRtcSignalTlsCertError:
        finish(L"服务器 TLS 证书校验失败，请核对服务器名称与根证书。", true);
        break;
    case MiniRtcSignalFailed:
        finish(L"服务器登录失败，请检查网络和服务器设置。", true);
        break;
    default: finish(L"与服务器的连接已中断。", true);
    }
}

void Room::bind(MiniRtcParams& params) {
    params.user_data = this;
    params.on_signal_status = [](MiniRtcSignalStatus status, const char*, size_t, void* context) {
        callback(context, [=](Room& room) { room.signal(status); });
    };
    params.on_connection_status = [](MiniRtcConnectionStatus status, const char* id, size_t n,
                                     void* context) {
        callback(context, [=](Room& room) { room.connection(status, span(id, n)); });
    };
    params.on_net_status_report = [](const char* local, size_t size, MiniRtcTraversalMode mode,
            const MiniRtcNetTrafficStats* stats, const char* remote, size_t count, void* context) {
        if (stats) callback(context, [=](Room& room) {
            room.network(span(local, size), span(remote, count), mode, *stats);
        });
    };
    params.on_receive_data_buffer = [](const char* data, size_t bytes, const char* remote,
            size_t count, const char* stream, size_t length, void* context) {
        callback(context, [=](Room& room) {
            room.receive(span(remote, count), span(stream, length), span(data, bytes));
        });
    };
}
} // namespace sailframe
