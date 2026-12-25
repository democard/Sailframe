// Standalone Android NDK regression test. Link video.cpp, libyuv, android and mediandk.
#include "../video.h"
#include "../vsync_watchdog.h"

#include <media/NdkImageReader.h>
#include <array>
#include <chrono>
#include <functional>
#include <future>

namespace {

struct Token {
  int renders = 0;
  std::promise<void>* failure = nullptr;
  std::function<void()> on_retain{};
};

void offer(sailframe::Video& video, Token& token, uint64_t decoded_us = 0) {
  MiniRtcNativeVideoFrame native{};
  native.struct_size = sizeof(native);
  native.width = native.height = 16;
  native.type = MiniRtcNativeVideoFrameAndroidMediaCodec;
  native.owner = &token;
  native.retain = [](void* owner) {
    auto& retain = static_cast<Token*>(owner)->on_retain;
    if (retain) retain();
  };
  native.release = [](void*) {};  // Tokens outlive the worker.
  native.payload.android_media_codec.render = [](void* owner, void* window) {
    if (!window) return 0;
    auto& token = *static_cast<Token*>(owner);
    ++token.renders;
    if (!token.failure) return 0;
    token.failure->set_value();
    return -1;
  };
  MiniRtcVideoFrame frame{};
  frame.width = native.width;
  frame.height = native.height;
  frame.decoded_timestamp = decoded_us;
  frame.native_frame = &native;
  video.offer(frame);
}

}  // namespace

int main() {
  using namespace std::chrono_literals;
  // 144 Hz display: the stream paused for 10 ticks, then a frame arrived
  // after the late-arrival window. A live clock still gets the next VSync.
  constexpr int64_t period = 1'000'000'000LL / 144;
  constexpr int64_t tick = 11 * period;
  constexpr int64_t late_frame = tick + period * 9 / 10;
  constexpr int64_t timeout = tick + period * 3 / 2;
  sailframe::VsyncWatchdog clock;
  clock.tick(tick);
  if (clock.wait_until(late_frame, period, period) != timeout || clock.missing()) return 11;
  if (clock.wait_until(timeout - 1, period, period) != timeout) return 12;
  if (clock.wait_until(timeout, period, period) || !clock.missing()) return 13;
  if (clock.wait_until(timeout + 1, timeout, period)) return 14;  // No recurring cap.
  clock.tick(timeout + period);
  if (clock.missing() || !clock.wait_until(timeout + 2 * period, timeout, period)) return 15;

  AImageReader* raw = nullptr;
  if (AImageReader_new(16, 16, AIMAGE_FORMAT_YUV_420_888, 2, &raw) != AMEDIA_OK) return 1;
  std::unique_ptr<AImageReader, decltype(&AImageReader_delete)> reader(raw, AImageReader_delete);
  ANativeWindow* window = nullptr;
  if (AImageReader_getWindow(reader.get(), &window) != AMEDIA_OK) return 2;

  std::promise<void> failed;
  Token first, obsolete, newest, late, broken{0, &failed};
  int successes = 0;
  sailframe::Video video([&](int, int) {
    // Enqueue from the worker itself so both arrive before it can drain the slot.
    if (++successes == 1) {
      offer(video, obsolete, 2);
      offer(video, newest, 3);
      offer(video, late, 2);  // Older decoder callback delivered out of order.
    } else if (successes == 2) {
      offer(video, broken, 3);  // A matching timestamp must still progress.
    }
  });
  video.setDisplayHz(24);
  ANativeWindow_acquire(window);
  video.setWindow(window);
  newest.on_retain = [&] {
    // A failed copy overtaking a valid offer must not cancel it.
    video.offer(MiniRtcVideoFrame{});
  };
  offer(video, first, 1);
  // No more external frames or VSyncs. Both pending submissions must progress.
  const auto status = failed.get_future().wait_for(2s);
  video.stop();
  if (status != std::future_status::ready) return 3;
  if (successes != 2 || obsolete.renders != 0 || newest.renders != 1 || late.renders != 0) return 4;
  auto totals = video.stats();
  if (totals.pending_replaced != 1 || totals.submit_failed != 1) return 5;

  // No VSync: an always-ready decoder should pay a single 10.4 ms watchdog
  // interval at 144 Hz, not 144 such intervals (1.5 s). Use distinct tokens.
  std::array<Token, 145> frames{};
  std::promise<void> complete;
  size_t next = 0;
  sailframe::Video uninterrupted([&](int, int) {
    if (++next < frames.size()) offer(uninterrupted, frames[next]);
    else complete.set_value();
  });
  uninterrupted.setDisplayHz(144);
  ANativeWindow_acquire(window);
  uninterrupted.setWindow(window);
  offer(uninterrupted, frames[0]);
  const auto progress = complete.get_future().wait_for(750ms);
  uninterrupted.stop();
  if (progress != std::future_status::ready) return 6;
  for (const auto& frame : frames) if (frame.renders != 1) return 7;

  // A valid frame acquired across a switch must not reach the next window.
  Token stale, fresh;
  std::promise<void> posted;
  int count = 0;
  sailframe::Video switched([&](int, int) { if (++count == 1) posted.set_value(); });
  ANativeWindow_acquire(window);
  switched.setWindow(window);
  stale.on_retain = [&] {
    ANativeWindow_acquire(window);
    switched.setWindow(window);
  };
  offer(switched, stale, 10);
  offer(switched, fresh, 1);
  const auto ready = posted.get_future().wait_for(2s);
  switched.stop();
  if (ready != std::future_status::ready || stale.renders || fresh.renders != 1) return 8;

  Token start, untimed, older, slow, delayed, quick;
  std::promise<void> holding, release, finished;
  std::future<void> copy;
  int mixed_count = 0;
  sailframe::Video mixed([&](int, int) {
    if (++mixed_count == 1) {
      offer(mixed, untimed);
      offer(mixed, older, 20);  // The untimed frame must not erase time 30.
    } else if (mixed_count == 2) {
      // Arrival: slow, delayed, quick. Commit: quick, slow, delayed.
      offer(mixed, slow, 40);
      release.set_value();
      if (copy.valid()) copy.get();
    } else if (mixed_count == 3) {
      finished.set_value();
    }
  });
  delayed.on_retain = [&] {
    holding.set_value();
    release.get_future().wait_for(1s);
  };
  slow.on_retain = [&] {
    copy = std::async(std::launch::async, [&] { offer(mixed, delayed); });
    if (holding.get_future().wait_for(1s) == std::future_status::ready)
      offer(mixed, quick, 35);
  };
  ANativeWindow_acquire(window);
  mixed.setWindow(window);
  offer(mixed, start, 30);
  const auto mixed_status = finished.get_future().wait_for(2s);
  mixed.stop();
  if (mixed_status != std::future_status::ready || older.renders || untimed.renders != 1) return 9;
  if (slow.renders != 1 || delayed.renders || quick.renders ||
      mixed.stats().pending_replaced != 1) return 10;
  return 0;
}
