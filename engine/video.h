#pragma once

#include <android/native_window.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <minirtc.h>

namespace sailframe {

// A single-slot handoff between MiniRTC and the Android window producer.
class Video final {
 public:
  // Runs on the presentation thread after submission, not after panel scanout.
  // Queue any UI work; do not synchronously switch windows or stop from here.
  using FramePosted = std::function<void(int, int)>;

  explicit Video(FramePosted callback);
  ~Video();

  // Consumes one ANativeWindow reference. A null pointer detaches the decoder.
  void setWindow(ANativeWindow* owned);
  // Gate direct Surface submissions to phase-locked display VSync intervals.
  void setDisplayHz(int hz);
  void vsync(int64_t frame_time_ns);
  void offer(const MiniRtcVideoFrame& frame);
  // Session totals survive Surface changes. A switch is not a replacement.
  struct Stats {
    uint64_t pending_replaced = 0;
    uint64_t submit_failed = 0;
  };
  Stats stats() const;
  // Call before destroying the peer. The object must outlive its callbacks.
  void stop();

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace sailframe
