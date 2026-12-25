#pragma once
#include "route_classify.h"
#include "ui/window.h"
#include <minirtc.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string_view>
#include <vector>

namespace sailframe {
struct ServerProfile;
// One Room per click on Start. Terminal events close the gate immediately;
// only the owning worker can consume events or tear down the RTC peer.
struct Event {
    enum Kind { login, online, link, path, packet, allow, send_files } kind;
    std::string remote, channel, data;
    bool encrypted = false;
    MiniRtcTraversalMode mode = MiniRtcTraversalUnknown;
    DirectRouteTier direct_tier = DirectRouteTier::Generic;
    int rtt = -1;
    double rtt_ms = -1;
    std::uint32_t video_bitrate_bps{}, video_rtp_packets{};
    std::uint32_t audio_bitrate_bps{}, audio_rtp_packets{};
    std::string video_encoder;
    std::vector<std::wstring> files;
};

class Room {
public:
    using Time = std::chrono::steady_clock::time_point;
    explicit Room(const ServerProfile& profile);
    explicit Room(const std::wstring& address);
    void bind(MiniRtcParams& params);
    View snapshot();
    void publish(const View& state);
    void accept();
    void queue_send_files(std::vector<std::wstring> paths);
    void finish(const wchar_t* reason = L"", bool error = false);
    void closed();
    bool next(Event& event, Time until);
    bool stopped() const { return stopped_.load(); }
    bool remote_ended() const { return remote_ended_.load(); }

private:
    void post(Event event);
    void end_locked(const wchar_t* reason, bool error);
    void connection(MiniRtcConnectionStatus, std::string_view remote);
    void signal(MiniRtcSignalStatus status);
    void network(std::string_view local, std::string_view remote,
                 MiniRtcTraversalMode, const MiniRtcNetTrafficStats&);
    void receive(std::string_view remote, std::string_view stream, std::string_view data);

    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Event> pending_;
    std::deque<Event> file_pending_;
    std::atomic_bool stopped_{false};
    std::atomic_bool remote_ended_{false};
    std::string guest_;
    bool encrypted_ = false;
    bool failed_ = false;
    View state_;
};
} // namespace sailframe
