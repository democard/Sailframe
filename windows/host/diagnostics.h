#pragma once

#include "media/screen.h"
#include <filesystem>
#include <mutex>
#include <string>

namespace sailframe {

// Per-session counters only. The output schema intentionally has no identity,
// endpoint, signal-message, input, or frame-content fields.
class SessionDiagnostics final {
public:
    explicit SessionDiagnostics(std::filesystem::path file = {});
    void capture(const Screen::CaptureReport&) noexcept;
    void send_result(int result, std::uint64_t call_us) noexcept;
    void network(MiniRtcTraversalMode route, std::uint32_t bitrate_bps,
                 std::uint32_t rtp_packets, double rtt_ms,
                 std::string_view encoder) noexcept;
    bool write_second() noexcept;

    static std::string format_line(const Screen::CaptureReport&, std::uint64_t api_zero,
                                   std::uint64_t api_nonzero, std::uint64_t api_call_us,
                                   std::uint32_t bitrate_bps,
                                   std::uint32_t rtp_packets, double rtt_ms,
                                   MiniRtcTraversalMode route, std::string_view encoder);

private:
    std::filesystem::path file_;
    std::mutex mutex_;
    Screen::CaptureReport capture_{};
    std::uint64_t api_zero_{}, api_nonzero_{};
    std::uint64_t api_call_us_{};
    std::uint32_t bitrate_bps_{}, rtp_packets_{};
    double rtt_ms_ = -1;
    MiniRtcTraversalMode route_ = MiniRtcTraversalUnknown;
    std::string encoder_;
    bool disabled_{};

    bool append(std::string_view) noexcept;
};

} // namespace sailframe
