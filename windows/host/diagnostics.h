#pragma once

#include "media/audio_capture.h"
#include "media/screen.h"
#include <atomic>
#include "sdk/video_probe.h"
#include "route_classify.h"
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

namespace sailframe {

// Per-session counters only. The output schema intentionally has no identity,
// endpoint, signal-message, input, or frame-content fields.
struct AudioSample {
    bool available = false;
    std::uint64_t chunks = 0;
    std::uint64_t silent_packets = 0;
    std::uint64_t discontinuities = 0;
    std::uint64_t timestamp_errors = 0;
    std::uint64_t reconfigs = 0;
    std::uint64_t max_nonsilent_gap_ms = 0;
    std::uint64_t send_ok = 0;
    std::uint64_t send_err = 0;
    std::uint32_t outbound_bitrate_bps = 0;
    std::uint32_t outbound_rtp_packets = 0;
};

class SessionDiagnostics final {
public:
    explicit SessionDiagnostics(std::filesystem::path file = {});
    // Single capture thread: send_result for each call, then capture seals the interval.
    [[nodiscard]] PacedVideoScopeV2 paced_video() noexcept { return PacedVideoScopeV2(probe_); }
    void send_result(int result, std::uint64_t call_us) noexcept;
    void capture(const Screen::CaptureReport&) noexcept;
    void audio_capture(const media::AudioCapture::CaptureStats&) noexcept;
    void audio_send_result(int result) noexcept;
    void audio_network(std::uint32_t bitrate_bps, std::uint32_t rtp_packets) noexcept;
    void network(MiniRtcTraversalMode route, std::uint32_t bitrate_bps,
                 std::uint32_t rtp_packets, double rtt_ms,
                 std::string_view encoder, DirectRouteTier tier = DirectRouteTier::Generic) noexcept;
    bool write_second() noexcept;

    static std::string format_line(const Screen::CaptureReport&, std::uint64_t api_zero,
                                   std::uint64_t api_nonzero, std::uint64_t api_call_us,
                                   std::uint32_t bitrate_bps,
                                   std::uint32_t rtp_packets, double rtt_ms,
                                   MiniRtcTraversalMode route, std::string_view encoder,
                                   DirectRouteTier tier = DirectRouteTier::Generic,
                                   const VideoSample& video = {},
                                   const AudioSample& audio = {});

private:
    std::filesystem::path file_;
    std::mutex mutex_;
    struct Calls {
        std::uint64_t zero{}, nonzero{}, us{};
    };
    Calls current_{}; // Capture thread only.
    VideoProbe probe_;
    VideoSample video_{};
    Screen::CaptureReport capture_{};
    Calls completed_{}; // Protected by mutex_, like capture_.
    std::uint32_t bitrate_bps_{}, rtp_packets_{};
    double rtt_ms_ = -1;
    MiniRtcTraversalMode route_ = MiniRtcTraversalUnknown;
    DirectRouteTier tier_ = DirectRouteTier::Generic;
    std::string encoder_;
    std::atomic<std::uint64_t> audio_send_ok_{0}, audio_send_err_{0};
    AudioSample audio_{};
    std::uint32_t audio_bitrate_bps_{}, audio_rtp_packets_{};

    bool append(std::string_view) noexcept;
};

} // namespace sailframe
