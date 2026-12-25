#pragma once
#include "frame_pump.h"
#include <stdexcept>

namespace sailframe::detail {
// Rational phase, expressed entirely in QPC ticks. No rounded period accumulates.
class Timeline {
public:
    Timeline(Tick frequency, int fps, Tick anchor)
        : hz_(frequency), fps_(fps), due_(anchor) {
        if (!valid(fps) || frequency < fps)
            throw std::invalid_argument("Invalid frame clock");
    }
    static bool valid(int fps) { return fps >= 1 && fps <= 144; }
    int fps() const { return fps_; }
    Tick due() const { return due_; }

    // Rebase late wakes to avoid two near-simultaneous callbacks after a stall.
    Tick wake(Tick now) {
        Tick lag = now - due_;
        if (lag <= hz_ / (2 * fps_)) return 0;
        due_ = now;
        phase_ = 0;
        return lag * fps_ / hz_;
    }

    // Apply the same grace window to the most recent deadline, even when
    // several are past. Earlier slots expire; only one sample can be due now.
    Tick advance(Tick done) {
        const Tick elapsed = done - due_;
        // Largest n for which floor((phase + n * hz) / fps) <= elapsed.
        const Tick passed = ((elapsed + 1) * fps_ - 1 - phase_) / hz_;
        const Tick span = passed * hz_ + phase_;
        if (passed && elapsed - span / fps_ <= hz_ / (2 * fps_)) {
            due_ = done;
            phase_ = span % fps_;
            return passed - 1;
        }
        due_ += (span + hz_) / fps_;
        phase_ = (span + hz_) % fps_;
        return passed;
    }

private:
    Tick hz_;
    int fps_;
    Tick due_, phase_{};
};
} // namespace sailframe::detail
