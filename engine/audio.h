#pragma once

#include <aaudio/AAudio.h>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace sailframe {

/**
 * Low-latency 48 kHz mono PCM16 output backed by AAudio.
 * Real-time callbacks only read/advance an SPSC ring buffer and never lock a mutex.
 */
class Audio final {
public:
    struct Stats {
        uint64_t offered_frames = 0;
        uint64_t offered_samples = 0;
        uint64_t underrun_samples = 0;
        uint64_t rebuffer_events = 0;
        uint64_t hard_skipped_samples = 0;
        uint64_t catchup_samples = 0;
        uint64_t overflow_dropped_samples = 0;
        uint32_t target_ms = 0;
        uint32_t queued_ms = 0;
        int32_t xrun_count = -1;
        uint32_t stream_reopens = 0;
    };

    Audio();
    ~Audio();

    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    void setEnabled(bool enabled);
    void offer(const int16_t* samples, size_t count);
    void stop();
    Stats stats() const;

private:
    static constexpr size_t kSampleRate = 48000;
    // Power-of-two ring capacity (~341 ms at 48 kHz) for lock-free wrapping.
    static constexpr size_t kRingCapacity = 16384;
    static constexpr size_t kRingMask = kRingCapacity - 1;
    // Adaptive playout target bounds (20 ms on clean LAN/P2P up to 80 ms on jittery Wi-Fi).
    static constexpr size_t kMinTargetSamples = 960;
    static constexpr size_t kMaxTargetSamples = 3840;
    // Backlog smoothing starts 40 ms above target; hard skip only triggers 100 ms above target.
    static constexpr size_t kCatchupStartMargin = 1920;
    static constexpr size_t kHardSkipMargin = 4800;
    // 1 ms linear fade/crossfade ramp at 48 kHz to prevent clicks on gaps/skips/recovery.
    static constexpr size_t kFadeSamples = 48;

    static aaudio_data_callback_result_t onData(
        AAudioStream* stream, void* userData, void* audioData, int32_t numFrames);
    static void onError(
        AAudioStream* stream, void* userData, aaudio_result_t error);

    bool ensureOpen();
    void closeStreamLocked();
    aaudio_data_callback_result_t render(int16_t* out, int32_t frames);

    mutable std::mutex streamMutex_;
    AAudioStream* stream_ = nullptr;
    std::vector<int16_t> ring_;
    std::atomic<size_t> writePos_{0};
    // Strictly owned and written only by the consumer (render).
    std::atomic<size_t> readPos_{0};
    std::atomic<bool> enabled_{true};
    std::atomic<uint64_t> resetEpoch_{0};
    std::atomic<bool> resetProducer_{false};
    std::atomic<bool> reopenNeeded_{false};
    std::atomic<bool> closed_{false};
    std::atomic<size_t> targetSamples_{kMinTargetSamples};

    // Lock-free telemetry counters.
    std::atomic<uint64_t> offeredFrames_{0};
    std::atomic<uint64_t> offeredSamples_{0};
    std::atomic<uint64_t> underrunSamples_{0};
    std::atomic<uint64_t> rebufferEvents_{0};
    std::atomic<uint64_t> hardSkippedSamples_{0};
    std::atomic<uint64_t> catchupSamples_{0};
    std::atomic<uint64_t> overflowDroppedSamples_{0};
    std::atomic<uint32_t> streamReopens_{0};

    // Producer thread (offer) jitter estimator state.
    bool hasLastOffer_ = false;
    std::chrono::steady_clock::time_point lastOfferTime_{};
    double jitterMs_ = 0.0;

    // Audio callback thread (render) state.
    uint64_t observedResetEpoch_ = 0;
    bool priming_ = true;
    bool hasStarted_ = false;
    bool needFadeIn_ = false;
    int16_t lastSample_ = 0;
};

} // namespace sailframe