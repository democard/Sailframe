#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

namespace sailframe {
using Tick = std::int64_t;
Tick clock_frequency();
Tick clock_now();

struct Slot {
    int fps;
    Tick due;      // QPC ticks on the requested timeline
    Tick started;  // Actual QPC ticks when capture was scheduled
};

enum class Result { submitted, idle, busy };
struct Counts {
    std::uint64_t submitted{}, idle{}, busy{}, skipped{};
    std::uint64_t near_deadlines{}; // Callback finished in the next slot's tolerance window.
};

class FramePump final {
public:
    using Capture = std::function<Result(Slot)>;
    using Report = std::function<void(const Counts&, Tick)>;

    explicit FramePump(int fps);
    ~FramePump();
    FramePump(const FramePump&) = delete;
    FramePump& operator=(const FramePump&) = delete;

    // Call once on the host's capture thread. No background thread is detached.
    // Stop and join that thread before releasing the pump or its dependencies.
    Counts run(const Capture& capture, const Report& report = {});
    bool set_fps(int fps);  // Concurrent, last request wins. False on invalid/stopped.
    void stop();            // Also wakes a pending wait, even at 1 FPS.

private:
    struct Signals;
    std::unique_ptr<Signals> signals_;
    std::atomic<int> rate_;
    std::atomic_flag started_ = ATOMIC_FLAG_INIT;
};
} // namespace sailframe
