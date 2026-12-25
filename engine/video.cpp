#include "video.h"
#include "vsync_watchdog.h"

#include <libyuv/convert_argb.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace sailframe {
namespace {

using Window = std::unique_ptr<ANativeWindow, decltype(&ANativeWindow_release)>;

// Capture a lease on a codec output or CPU surface, never on the borrowed
// descriptor. Discarding an unsubmitted lease gives its slot back to the codec.
struct Frame {
  int width = 0, height = 0;
  std::unique_ptr<void, void (*)(void*)> lease{nullptr, nullptr};
  int (*present)(void*, void*) = nullptr;
  MiniRtcCpuNv12Frame nv12{};
  std::vector<uint8_t> packed;

  static std::unique_ptr<Frame> take(const MiniRtcVideoFrame& source) {
    const auto w = source.width, h = source.height;
    if (!w || !h || ((w | h) & 1) || w > 8192 || h > 8192) return {};
    auto f = std::make_unique<Frame>();
    f->width = static_cast<int>(w);
    f->height = static_cast<int>(h);

    auto* native = source.native_frame;
    if (native && (native->struct_size < sizeof(*native) || native->width != w ||
                   native->height != h || !native->owner)) native = nullptr;
    if (native && native->retain && native->release) {
      if (native->type == MiniRtcNativeVideoFrameAndroidMediaCodec) {
        f->present = native->payload.android_media_codec.render;
      } else if (native->type == MiniRtcNativeVideoFrameCpuNv12) {
        const auto& p = native->payload.cpu_nv12;
        if (p.y_plane && p.uv_plane && p.y_stride >= w && p.y_stride <= INT_MAX &&
            p.uv_stride >= w && p.uv_stride <= INT_MAX) f->nv12 = p;
      }
      if (f->present || f->nv12.y_plane) {
        native->retain(native->owner);
        f->lease = decltype(lease)(native->owner, native->release);
        return f;
      }
    }

    const size_t area = size_t(w) * h;
    const size_t bytes = area + area / 2;
    if (source.data && source.size >= bytes) {
      f->packed.assign(source.data, source.data + bytes);
    } else {
      if (!native || !native->copy_to_nv12) return {};
      f->packed.resize(bytes);
      if (native->copy_to_nv12(native->owner, f->packed.data(), bytes)) return {};
    }
    f->nv12 = {f->packed.data(), f->packed.data() + area, w, w};
    return f;
  }
};

class Output {
 public:
  void replace(Window next) {
    detach();
    window_ = std::move(next);
    width_ = height_ = 0;
  }

  bool submit(std::unique_ptr<Frame> f) {
    if (f->present) {
      if (f->present(f->lease.get(), window_.get()) != 0) return false;
      // Even a consumed token can switch the codec back to its placeholder.
      attachment_ = std::move(f);
      width_ = height_ = 0;
      return true;
    }

    // Software decoder: the Surface may be either a GL consumer or a direct
    // window. RGBA8888 works with both and does not require a YUV gralloc lock.
    detach();
    const int w = f->width, h = f->height;
    if (width_ != w || height_ != h) {
      if (ANativeWindow_setBuffersGeometry(window_.get(), w, h, WINDOW_FORMAT_RGBA_8888))
        return false;
      width_ = w;
      height_ = h;
    }
    ANativeWindow_Buffer target{};
    if (ANativeWindow_lock(window_.get(), &target, nullptr)) return false;
    const auto& p = f->nv12;
    // libyuv names its little-endian RGBA bytes ABGR.
    const bool written = target.bits && target.format == WINDOW_FORMAT_RGBA_8888 &&
        target.width == w && target.height == h && target.stride >= w &&
        target.stride <= INT_MAX / 4 &&
        libyuv::NV12ToABGR(p.y_plane, static_cast<int>(p.y_stride), p.uv_plane,
                           static_cast<int>(p.uv_stride), static_cast<uint8_t*>(target.bits),
                           target.stride * 4, w, h) == 0;
    return ANativeWindow_unlockAndPost(window_.get()) == 0 && written;
  }

 private:
  void detach() {
    if (!attachment_) return;
    attachment_->present(attachment_->lease.get(), nullptr);
    attachment_.reset();
  }

  Window window_{nullptr, ANativeWindow_release};
  std::unique_ptr<Frame> attachment_;
  int width_ = 0, height_ = 0;
};

int64_t abs_i64(int64_t v) { return v < 0 ? -v : v; }

int64_t now_ns() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

}  // namespace

struct Video::State {
  explicit State(FramePosted listener)
      : posted(std::move(listener)), worker([this] { run(); }) {}

  void setDisplayHz(int hz) {
    std::lock_guard lock(mailbox);
    const int clamped = (hz >= 24 && hz <= 240) ? hz : 0;
    if (display_hz == clamped && (clamped != 0 || vsync_period_ns == 0)) return;
    display_hz = clamped;
    vsync_period_ns = clamped > 0 ? (1'000'000'000LL / clamped) : 0;
    vsync_due = false;
    watchdog = {};
    vsync_open_until_ns = 0;
    last_vsync_ns = 0;
    pending_period_streak = 0;
    if (pending) wake.notify_one();  // Recompute the current frame's deadline.
  }

  void vsync(int64_t frame_time_ns) {
    std::lock_guard lock(mailbox);
    if (!accepting) return;
    if (frame_time_ns > 0) {
      if (frame_time_ns <= last_vsync_ns) return;
      if (!watchdog.missing() && last_vsync_ns > 0) {
        const int64_t delta = frame_time_ns - last_vsync_ns;
        // Accept valid single-VSync hardware intervals (22 Hz – 285 Hz).
        if (delta >= 3'500'000LL && delta <= 45'000'000LL) {
          if (vsync_period_ns <= 0) {
            vsync_period_ns = delta;
            pending_period_streak = 0;
          } else if (abs_i64(delta - vsync_period_ns) <= 1'500'000LL) {
            vsync_period_ns = (vsync_period_ns * 3 + delta) / 4;
            pending_period_streak = 0;
          } else {
            if (pending_period_streak > 0 &&
                abs_i64(delta - candidate_period_ns) <= 2'000'000LL) {
              ++pending_period_streak;
            } else {
              candidate_period_ns = delta;
              pending_period_streak = 1;
            }
            if (pending_period_streak >= 2) {
              vsync_period_ns = delta;
              pending_period_streak = 0;
            }
          }
        }
      }
      last_vsync_ns = frame_time_ns;
    }
    const int64_t now = now_ns();
    watchdog.tick(now);
    if (vsync_period_ns <= 0) return;
    // Only guard against double-queuing immediately after an idle-bypass submit.
    // Never skip a consecutive hardware VSync due to worker wakeup/IPC jitter.
    if (last_submit_was_idle && last_submit_ns != 0 &&
        (now - last_submit_ns) < (vsync_period_ns / 2)) {
      if (pending) wake.notify_one();
      return;
    }
    if (pending) {
      vsync_due = true;
      vsync_open_until_ns = 0;
      wake.notify_one();
    } else {
      // Short 75% late-arrival window so a frame arriving after an empty
      // VSync still hits this refresh cycle instead of getting overwritten.
      vsync_open_until_ns = now + (vsync_period_ns * 75) / 100;
    }
  }

  // Only the presentation thread touches Output. Switching windows is a
  // synchronous command, so Java can safely release the old Surface on return.
  void change(ANativeWindow* owned, bool finish) {
    Window next{owned, ANativeWindow_release};
    std::lock_guard serial(control);
    std::unique_lock lock(mailbox);
    if (stopped) return;
    ++window_generation;
    published_ticket = last_decoded_us = 0;
    last_was_timed = false;
    accepting = false;
    vsync_due = false;
    watchdog = {};
    last_submit_ns = 0;
    last_vsync_ns = 0;
    candidate_period_ns = 0;
    pending_period_streak = 0;
    vsync_open_until_ns = 0;
    last_submit_was_idle = false;
    auto discard = std::move(pending);
    requested = std::move(next);
    switching = true;
    stopped = finish;
    wake.notify_one();
    switched.wait(lock, [this] { return !switching; });
    lock.unlock();
    if (finish) worker.join();
  }

  void enqueue(const MiniRtcVideoFrame& source) {
    std::unique_lock lock(mailbox);
    if (!accepting) return;
    // The decoder's drain thread and input retry path can deliver callbacks
    // out of order. Compare local decode times, not remote capture clocks.
    const auto decoded_us = source.decoded_timestamp;
    if (decoded_us && decoded_us < last_decoded_us) return;
    const auto generation = window_generation;
    const auto id = ++ticket;
    lock.unlock();
    auto f = Frame::take(source);
    if (!f) return;
    lock.lock();
    // Commit only successful copies. A failed newer offer cannot invalidate
    // the last usable frame. Ties and untimed frames use callback order.
    const bool stale = decoded_us && decoded_us < last_decoded_us;
    const bool later_decode = last_was_timed && decoded_us > last_decoded_us;
    if (generation == window_generation && !stale && (later_decode || id > published_ticket)) {
      // An untimed picture cannot erase the last known decode time, and a
      // slow newer decode cannot reopen the slot for older untimed copies.
      published_ticket = std::max(published_ticket, id);
      last_decoded_us = std::max(last_decoded_us, decoded_us);
      last_was_timed = decoded_us != 0;
      pending.swap(f);
      if (f) ++totals.pending_replaced;
      else wake.notify_one();  // Arm a deadline even before this frame is due.
    }
    lock.unlock();  // Do not return dropped tokens while holding the mailbox.
  }

  void run() {
    Output output;
    std::unique_lock lock(mailbox);
    for (;;) {
      wake.wait(lock, [this] { return switching || pending; });
      if (switching) {
        auto next = std::move(requested);
        const bool hasWindow = bool(next);
        lock.unlock();
        output.replace(std::move(next));
        lock.lock();
        accepting = hasWindow;
        switching = false;
        switched.notify_one();
        if (stopped) return;
      } else {
        const int64_t now = now_ns();
        const bool from_vsync =
            vsync_due || (vsync_open_until_ns > 0 && now <= vsync_open_until_ns);
        const auto deadline = from_vsync ? 0 : watchdog.wait_until(now, last_submit_ns, vsync_period_ns);
        if (deadline) {
          // Replacements keep the original deadline; switches interrupt the wait.
          using namespace std::chrono;
          wake.wait_until(lock, time_point<steady_clock, nanoseconds>{nanoseconds{deadline}});
          continue;
        }
        auto frame = std::move(pending);
        vsync_due = false;
        vsync_open_until_ns = 0;
        last_submit_ns = now;
        last_submit_was_idle = !from_vsync;
        lock.unlock();
        const int w = frame->width, h = frame->height;
        const bool submitted = output.submit(std::move(frame));
        if (submitted && posted) posted(w, h);
        lock.lock();
        if (!submitted) ++totals.submit_failed;
      }
    }
  }

  const FramePosted posted;
  std::mutex control, mailbox;
  std::condition_variable wake, switched;
  Stats totals;
  uint64_t window_generation = 0, ticket = 0, published_ticket = 0, last_decoded_us = 0;
  bool last_was_timed = false;
  int display_hz = 0;
  int64_t vsync_period_ns = 0;
  int64_t last_submit_ns = 0;
  int64_t last_vsync_ns = 0;
  int64_t candidate_period_ns = 0;
  int64_t vsync_open_until_ns = 0;
  int pending_period_streak = 0;
  bool vsync_due = false;
  VsyncWatchdog watchdog;
  bool last_submit_was_idle = false;
  bool stopped = false, accepting = false, switching = false;
  Window requested{nullptr, ANativeWindow_release};
  std::unique_ptr<Frame> pending;
  std::thread worker;  // Last: all mailbox state must exist before run().
};

Video::Video(FramePosted callback) : state_(std::make_unique<State>(std::move(callback))) {}
Video::~Video() { stop(); }
void Video::setWindow(ANativeWindow* owned) { state_->change(owned, false); }
void Video::setDisplayHz(int hz) { state_->setDisplayHz(hz); }
void Video::vsync(int64_t frame_time_ns) { state_->vsync(frame_time_ns); }
void Video::offer(const MiniRtcVideoFrame& frame) { state_->enqueue(frame); }
Video::Stats Video::stats() const {
  std::lock_guard lock(state_->mailbox);
  return state_->totals;
}
void Video::stop() { state_->change(nullptr, true); }

}  // namespace sailframe
