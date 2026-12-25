#include "timeline.h"
#include <windows.h>
#include <system_error>

namespace sailframe {
namespace {
[[noreturn]] void win_error(const char* what) {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), what);
}
struct Close {
    void operator()(HANDLE h) const { CloseHandle(h); }
};
using Handle = std::unique_ptr<void, Close>;
} // namespace

Tick clock_frequency() {
    LARGE_INTEGER value;
    if (!QueryPerformanceFrequency(&value)) win_error("QueryPerformanceFrequency");
    return value.QuadPart;
}

Tick clock_now() {
    LARGE_INTEGER value;
    if (!QueryPerformanceCounter(&value)) win_error("QueryPerformanceCounter");
    return value.QuadPart;
}

struct FramePump::Signals {
    Handle changed, timer;
    Signals() {
        changed.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
        if (!changed) win_error("CreateEvent");
        timer.reset(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_MODIFY_STATE | SYNCHRONIZE));
        if (!timer) win_error("CreateWaitableTimerEx");
    }
    void wake() {
        if (!SetEvent(changed.get())) win_error("SetEvent");
    }
    void wait(Tick remaining, Tick hz) {
        LARGE_INTEGER relative;
        relative.QuadPart = -((remaining * 10000000 + hz - 1) / hz);
        if (!SetWaitableTimerEx(timer.get(), &relative, 0, nullptr, nullptr, nullptr, 0))
            win_error("SetWaitableTimerEx");
        HANDLE handles[]{changed.get(), timer.get()};
        if (WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_FAILED)
            win_error("WaitForMultipleObjects");
    }
};

FramePump::FramePump(int fps) : rate_(fps) {
    if (!detail::Timeline::valid(fps)) throw std::invalid_argument("FPS must be 1..144");
    signals_ = std::make_unique<Signals>();
}
FramePump::~FramePump() = default;

bool FramePump::set_fps(int fps) {
    if (!detail::Timeline::valid(fps)) return false;
    int old = rate_.load();
    while (old > 0) {
        if (old == fps) return true;
        if (rate_.compare_exchange_weak(old, fps)) {
            signals_->wake();
            return true;
        }
    }
    return false;
}

void FramePump::stop() {
    if (rate_.exchange(0)) signals_->wake();
}

Counts FramePump::run(const Capture& capture, const Report& report) {
    if (!capture || started_.test_and_set()) throw std::logic_error("Expected one capture loop");
    struct Finish {
        std::atomic<int>& rate;
        ~Finish() { rate.store(0); }
    } finish{rate_};
    Counts counts;
    const int initial = rate_.load();
    if (!initial) return counts;

    const Tick hz = clock_frequency();
    Tick last = clock_now();
    Tick report_at = last;
    detail::Timeline timeline(hz, initial, last);
    bool sampled = false;
    while (int desired = rate_.load()) {
        if (desired != timeline.fps()) {
            timeline = detail::Timeline(hz, desired, last);
            if (sampled) timeline.advance(last);
        }
        Tick now = clock_now();
        if (now < timeline.due()) {
            signals_->wait(timeline.due() - now, hz);
            continue; // Recheck both the rate request and QPC after every wake.
        }
        if (rate_.load() != desired) continue;
        last = now;
        sampled = true;
        const Tick due = timeline.due();
        counts.skipped += timeline.wake(now);
        switch (capture({desired, due, now})) {
        case Result::submitted: ++counts.submitted; break;
        case Result::idle: ++counts.idle; break;
        case Result::busy: ++counts.busy; break;
        }
        const Tick after = clock_now();
        const auto skipped = timeline.advance(after);
        counts.skipped += skipped;
        if (!skipped && timeline.due() == after) ++counts.near_deadlines;
        if (report && after - report_at >= hz) {
            try { report(counts, after - report_at); } catch (...) { /* diagnostics never stop capture */ }
            report_at = after;
        }
    }
    return counts;
}
} // namespace sailframe
