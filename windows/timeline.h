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

    // First slot strictly after the last callback completed. O(1) even after sleep.
    Tick advance(Tick done) {
        // Invert floor((phase + steps * hz) / fps) >= elapsed + 1.
        const Tick elapsed = done - due_;
        const Tick skipped = ((elapsed + 1) * fps_ - 1 - phase_) / hz_;
        const Tick span = (1 + skipped) * hz_ + phase_;
        due_ += span / fps_;
        phase_ = span % fps_;
        return skipped;
    }

private:
    Tick hz_;
    int fps_;
    Tick due_, phase_{};
};
} // namespace sailframe::detail
