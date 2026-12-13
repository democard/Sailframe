#pragma once

#include <windows.h>
#include <minirtc.h>
#include <functional>
#include <memory>
#include <cstdint>

namespace sailframe {
// Create only after the host has approved this peer. Both callbacks run on
// the capture thread. Post shutdown to the owner; stop() waits for that thread.
class Screen final {
public:
    using Submit = std::function<void(const MiniRtcVideoFrame&)>;
    using Failed = std::function<void()>;
    struct CaptureReport {
        double interval_ms{};
        int target_fps{};
        std::uint64_t slots{}, idle_slots{}, busy_slots{}, skipped_slots{};
        std::uint64_t new_dxgi_frames{};
        double dxgi_new_fps{};
        double dxgi_cadence_ms{};
        std::uint64_t gpu_frames{}, gpu_busy{}, gpu_failures{}, cpu_frames{};
        std::uint64_t gpu_call_us{}, cpu_convert_us{};
        long gpu_fallback_hr{};
        const char* gpu_fallback_reason = "none";
    };
    using Report = std::function<void(const CaptureReport&)>;

    Screen(int fps, Submit, Failed, Report = {});
    ~Screen();
    RECT bounds() const;
    void set_fps(int fps);
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace sailframe
