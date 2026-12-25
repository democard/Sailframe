#pragma once

#include <cstdint>

namespace sailframe {

// All times use the presentation thread's steady clock. Choreographer's
// frame timestamp describes the display period, not callback receipt.
class VsyncWatchdog {
 public:
  void tick(int64_t now_ns) {
    received_ns_ = now_ns;
    missing_ = false;
  }

  bool missing() const { return missing_; }

  // Zero => submit now. Before the first tick, allow one first-frame bypass.
  // Once ticks start, only a gap in ticks (not in video) can lose the clock.
  int64_t wait_until(int64_t now_ns, int64_t last_submit_ns, int64_t period_ns) {
    if (missing_ || period_ns <= 0 || last_submit_ns == 0) return 0;
    const auto anchor = received_ns_ ? received_ns_ : last_submit_ns;
    const auto deadline = anchor + period_ns * 3 / 2;
    if (now_ns < deadline) return deadline;
    missing_ = true;
    return 0;
  }

 private:
  int64_t received_ns_ = 0;
  bool missing_ = false;
};

}  // namespace sailframe
