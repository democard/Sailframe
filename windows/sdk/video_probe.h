#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

namespace sailframe {

struct VideoSample {
    bool available{};
    int budget_fps{}, admission_fps{};
    std::uint64_t observed{}, key_wait{}, rate_control{}, pacer{}, busy{}, admitted{};
    std::uint64_t encode_calls{}, encoded{}, encode_negative{};
    std::uint32_t width{}, height{};
    std::uint64_t paused{}, no_budget{}, not_ready{};
    std::uint64_t queue_full{}, packet_expired{};
    std::int64_t max_pacer_ms{-1}, max_oldest_ms{-1}, max_encode_queue_ms{-1};

    void observe_pacer(std::int64_t expected, std::int64_t oldest,
                       bool full, bool expired) noexcept {
        max_pacer_ms = std::max(max_pacer_ms, expected);
        max_oldest_ms = std::max(max_oldest_ms, oldest);
        queue_full += full;
        packet_expired += expired;
        pacer += full || expired;
    }
};

// Only these counters cross the encode queue. A late callback can outlive the
// session, but it cannot write to a subsequent session or retain the host.
struct EncoderCounters {
    std::atomic<std::uint64_t> calls{}, outputs{}, negative{};
    std::atomic<std::uint64_t> dimensions{};
    std::atomic<std::int64_t> max_queue_ms{-1};

    void queued(std::int64_t delay_ms) noexcept {
        auto prior = max_queue_ms.load(std::memory_order_relaxed);
        while (delay_ms > prior && !max_queue_ms.compare_exchange_weak(
                   prior, delay_ms, std::memory_order_relaxed)) {}
    }

    void output(std::uint32_t width, std::uint32_t height) noexcept {
        dimensions.store((std::uint64_t{width} << 32) | height, std::memory_order_relaxed);
        outputs.fetch_add(1, std::memory_order_release);
    }
};

struct VideoProbe {
    VideoSample current;
    std::shared_ptr<EncoderCounters> encoder = std::make_shared<EncoderCounters>();

    // Called by the capture thread at the same boundary as the API counters.
    void finish(VideoSample& completed) noexcept {
        completed.available = current.available;
        completed.budget_fps = current.budget_fps;
        completed.admission_fps = current.admission_fps;
        completed.observed += std::exchange(current.observed, 0);
        completed.paused += std::exchange(current.paused, 0);
        completed.no_budget += std::exchange(current.no_budget, 0);
        completed.not_ready += std::exchange(current.not_ready, 0);
        completed.queue_full += std::exchange(current.queue_full, 0);
        completed.packet_expired += std::exchange(current.packet_expired, 0);
        completed.max_pacer_ms = std::max(completed.max_pacer_ms,
                                           std::exchange(current.max_pacer_ms, -1));
        completed.max_oldest_ms = std::max(completed.max_oldest_ms,
                                            std::exchange(current.max_oldest_ms, -1));
        completed.max_encode_queue_ms = std::max(completed.max_encode_queue_ms,
            encoder->max_queue_ms.exchange(-1, std::memory_order_relaxed));
        completed.key_wait += std::exchange(current.key_wait, 0);
        completed.rate_control += std::exchange(current.rate_control, 0);
        completed.pacer += std::exchange(current.pacer, 0);
        completed.busy += std::exchange(current.busy, 0);
        completed.admitted += std::exchange(current.admitted, 0);
        completed.encode_calls += encoder->calls.exchange(0, std::memory_order_relaxed);
        const auto outputs = encoder->outputs.exchange(0, std::memory_order_acquire);
        completed.encoded += outputs;
        if (outputs) {
            const auto size = encoder->dimensions.load(std::memory_order_relaxed);
            completed.width = static_cast<std::uint32_t>(size >> 32);
            completed.height = static_cast<std::uint32_t>(size);
        }
        completed.encode_negative += encoder->negative.exchange(0, std::memory_order_relaxed);
    }
};

// Only use around a send already paced by the host. In the static Windows SDK,
// synchronous admission can skip its second clock. Only counters cross threads.
// Unmodified SDKs ignore this slot and keep their original admission policy.
class PacedVideoScopeV2 final {
public:
    explicit PacedVideoScopeV2(VideoProbe& probe) noexcept
        : previous_(std::exchange(active_, &probe)) {}
    ~PacedVideoScopeV2() { active_ = previous_; }
    PacedVideoScopeV2(const PacedVideoScopeV2&) = delete;
    PacedVideoScopeV2& operator=(const PacedVideoScopeV2&) = delete;
    static VideoProbe* active() noexcept { return active_; }
private:
    inline static thread_local VideoProbe* active_ = nullptr;
    VideoProbe* previous_;
};

} // namespace sailframe
