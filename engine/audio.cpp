#include "audio.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace sailframe {

Audio::Audio() : ring_(kRingCapacity, 0) {}

Audio::~Audio() {
    stop();
}

void Audio::setEnabled(bool enabled) {
    const bool previous = enabled_.exchange(enabled, std::memory_order_acq_rel);
    if (!enabled) {
        resetEpoch_.fetch_add(1, std::memory_order_release);
        resetProducer_.store(true, std::memory_order_release);
        std::lock_guard<std::mutex> lock(streamMutex_);
        closeStreamLocked();
    } else if (!previous && !closed_.load(std::memory_order_acquire)) {
        resetEpoch_.fetch_add(1, std::memory_order_release);
        resetProducer_.store(true, std::memory_order_release);
    }
}

void Audio::offer(const int16_t* samples, size_t count) {
    if (!samples || count == 0 || closed_.load(std::memory_order_acquire) ||
        !enabled_.load(std::memory_order_acquire)) {
        return;
    }
    if (reopenNeeded_.exchange(false, std::memory_order_acq_rel)) {
        {
            std::lock_guard<std::mutex> lock(streamMutex_);
            closeStreamLocked();
        }
        streamReopens_.fetch_add(1, std::memory_order_relaxed);
    }
    if (!stream_) ensureOpen();

    if (resetProducer_.exchange(false, std::memory_order_acq_rel)) {
        hasLastOffer_ = false;
        jitterMs_ = 0.0;
        targetSamples_.store(kMinTargetSamples, std::memory_order_relaxed);
    }

    const auto now = std::chrono::steady_clock::now();
    if (hasLastOffer_) {
        const double dtMs = std::chrono::duration<double, std::milli>(now - lastOfferTime_).count();
        const double expectedMs = static_cast<double>(count) * 1000.0 / static_cast<double>(kSampleRate);
        if (dtMs > 250.0) {
            jitterMs_ = 0.0;
        } else {
            const double delta = std::fabs(dtMs - expectedMs);
            jitterMs_ = std::clamp(jitterMs_ + (delta - jitterMs_) * 0.125, 0.0, 60.0);
        }
    } else {
        hasLastOffer_ = true;
    }
    lastOfferTime_ = now;
    const size_t target = std::clamp(
        kMinTargetSamples + static_cast<size_t>(jitterMs_ * 3.0 * 48.0),
        kMinTargetSamples, kMaxTargetSamples);
    targetSamples_.store(target, std::memory_order_relaxed);

    offeredFrames_.fetch_add(1, std::memory_order_relaxed);
    offeredSamples_.fetch_add(count, std::memory_order_relaxed);

    const size_t write = writePos_.load(std::memory_order_relaxed);
    const size_t read = readPos_.load(std::memory_order_acquire);
    const size_t used = write - read;
    const size_t freeSpace = used < kRingCapacity ? kRingCapacity - used : 0;
    const size_t toWrite = std::min(count, freeSpace);
    const size_t dropped = count - toWrite;
    if (dropped > 0) {
        overflowDroppedSamples_.fetch_add(dropped, std::memory_order_relaxed);
    }
    // Keep newest samples if the ring is full without mutating readPos_.
    for (size_t i = 0; i < toWrite; ++i) {
        ring_[(write + i) & kRingMask] = samples[dropped + i];
    }
    writePos_.store(write + toWrite, std::memory_order_release);
}

void Audio::stop() {
    if (closed_.exchange(true, std::memory_order_acq_rel)) return;
    enabled_.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> lock(streamMutex_);
    closeStreamLocked();
}

Audio::Stats Audio::stats() const {
    Stats s{};
    s.offered_frames = offeredFrames_.load(std::memory_order_relaxed);
    s.offered_samples = offeredSamples_.load(std::memory_order_relaxed);
    s.underrun_samples = underrunSamples_.load(std::memory_order_relaxed);
    s.rebuffer_events = rebufferEvents_.load(std::memory_order_relaxed);
    s.hard_skipped_samples = hardSkippedSamples_.load(std::memory_order_relaxed);
    s.catchup_samples = catchupSamples_.load(std::memory_order_relaxed);
    s.overflow_dropped_samples = overflowDroppedSamples_.load(std::memory_order_relaxed);
    s.stream_reopens = streamReopens_.load(std::memory_order_relaxed);
    const size_t target = targetSamples_.load(std::memory_order_relaxed);
    const size_t write = writePos_.load(std::memory_order_acquire);
    const size_t read = readPos_.load(std::memory_order_acquire);
    const size_t queued = write >= read ? (write - read) : 0;
    s.target_ms = static_cast<uint32_t>(target * 1000 / kSampleRate);
    s.queued_ms = static_cast<uint32_t>(queued * 1000 / kSampleRate);
    {
        std::lock_guard<std::mutex> lock(streamMutex_);
        if (stream_) {
            s.xrun_count = AAudioStream_getXRunCount(stream_);
        }
    }
    return s;
}

bool Audio::ensureOpen() {
    std::lock_guard<std::mutex> lock(streamMutex_);
    if (stream_ || closed_.load(std::memory_order_acquire)) return stream_ != nullptr;

    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) return false;

    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setSampleRate(builder, static_cast<int32_t>(kSampleRate));
    AAudioStreamBuilder_setChannelCount(builder, 1);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
#if __ANDROID_API__ >= 28
    AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_MEDIA);
    AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_MUSIC);
#endif
    AAudioStreamBuilder_setDataCallback(builder, &Audio::onData, this);
    AAudioStreamBuilder_setErrorCallback(builder, &Audio::onError, this);

    AAudioStream* created = nullptr;
    const aaudio_result_t openResult = AAudioStreamBuilder_openStream(builder, &created);
    AAudioStreamBuilder_delete(builder);
    if (openResult != AAUDIO_OK || !created) return false;

    const int32_t burst = AAudioStream_getFramesPerBurst(created);
    if (burst > 0) {
        AAudioStream_setBufferSizeInFrames(created, burst * 3);
    }
    if (AAudioStream_requestStart(created) != AAUDIO_OK) {
        AAudioStream_close(created);
        return false;
    }
    stream_ = created;
    return true;
}

void Audio::closeStreamLocked() {
    if (!stream_) return;
    AAudioStream* closing = stream_;
    stream_ = nullptr;
    AAudioStream_requestStop(closing);
    AAudioStream_close(closing);
}

aaudio_data_callback_result_t Audio::onData(
    AAudioStream*, void* userData, void* audioData, int32_t numFrames) {
    auto* self = static_cast<Audio*>(userData);
    return self->render(static_cast<int16_t*>(audioData), numFrames);
}

void Audio::onError(AAudioStream*, void* userData, aaudio_result_t) {
    auto* self = static_cast<Audio*>(userData);
    self->reopenNeeded_.store(true, std::memory_order_release);
}

aaudio_data_callback_result_t Audio::render(int16_t* out, int32_t frames) {
    if (!out || frames <= 0) return AAUDIO_CALLBACK_RESULT_CONTINUE;
    const size_t wanted = static_cast<size_t>(frames);
    if (closed_.load(std::memory_order_acquire) ||
        !enabled_.load(std::memory_order_acquire)) {
        std::memset(out, 0, wanted * sizeof(int16_t));
        priming_ = true;
        hasStarted_ = false;
        needFadeIn_ = false;
        lastSample_ = 0;
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    const uint64_t epoch = resetEpoch_.load(std::memory_order_acquire);
    if (epoch != observedResetEpoch_) {
        const size_t write = writePos_.load(std::memory_order_acquire);
        readPos_.store(write, std::memory_order_release);
        observedResetEpoch_ = epoch;
        priming_ = true;
        hasStarted_ = false;
        needFadeIn_ = false;
        lastSample_ = 0;
        std::memset(out, 0, wanted * sizeof(int16_t));
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    size_t read = readPos_.load(std::memory_order_relaxed);
    const size_t write = writePos_.load(std::memory_order_acquire);
    size_t avail = write - read;
    const size_t target = std::min(targetSamples_.load(std::memory_order_relaxed), kMaxTargetSamples);

    if (priming_) {
        if (avail < target) {
            std::memset(out, 0, wanted * sizeof(int16_t));
            if (hasStarted_) {
                underrunSamples_.fetch_add(wanted, std::memory_order_relaxed);
            }
            return AAUDIO_CALLBACK_RESULT_CONTINUE;
        }
        priming_ = false;
        needFadeIn_ = true;
        hasStarted_ = true;
    }

    if (avail == 0) {
        const size_t fade = std::min(wanted, kFadeSamples);
        for (size_t i = 0; i < fade; ++i) {
            const float gain = static_cast<float>(fade - 1 - i) / static_cast<float>(fade);
            out[i] = static_cast<int16_t>(static_cast<float>(lastSample_) * gain);
        }
        if (fade < wanted) {
            std::memset(out + fade, 0, (wanted - fade) * sizeof(int16_t));
        }
        priming_ = true;
        needFadeIn_ = true;
        lastSample_ = 0;
        underrunSamples_.fetch_add(wanted, std::memory_order_relaxed);
        rebufferEvents_.fetch_add(1, std::memory_order_relaxed);
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    // Consumer-only severe-backlog skip with short crossfade to prevent clicks.
    bool didHardSkip = false;
    size_t oldRead = read;
    if (avail > target + kHardSkipMargin && avail > wanted) {
        const size_t maxSkip = avail - wanted;
        const size_t skip = std::min(avail - target, maxSkip);
        if (skip > 0) {
            oldRead = read;
            read += skip;
            avail -= skip;
            didHardSkip = true;
            hardSkippedSamples_.fetch_add(skip, std::memory_order_relaxed);
        }
    }

    size_t consumed = 0;
    size_t validCount = 0;
    if (!didHardSkip && avail > target + kCatchupStartMargin && avail > wanted && wanted > 1) {
        // Smooth WebRTC-style time-compression catch-up (max ~6.25% speedup).
        const size_t maxExtra = std::max<size_t>(1, wanted / 16);
        size_t extra = std::clamp((avail - target - kCatchupStartMargin) / 32, size_t{1}, maxExtra);
        extra = std::min(extra, avail - wanted);
        const size_t consume = wanted + extra;
        const double step = static_cast<double>(consume - 1) / static_cast<double>(wanted - 1);
        for (size_t i = 0; i < wanted; ++i) {
            const double pos = static_cast<double>(i) * step;
            const size_t idx0 = std::min(static_cast<size_t>(pos), consume - 1);
            const size_t idx1 = std::min(idx0 + 1, consume - 1);
            const double frac = pos - static_cast<double>(idx0);
            const double s0 = static_cast<double>(ring_[(read + idx0) & kRingMask]);
            const double s1 = static_cast<double>(ring_[(read + idx1) & kRingMask]);
            out[i] = static_cast<int16_t>(std::lround(s0 + (s1 - s0) * frac));
        }
        catchupSamples_.fetch_add(extra, std::memory_order_relaxed);
        consumed = consume;
        validCount = wanted;
    } else {
        const size_t take = std::min(wanted, avail);
        for (size_t i = 0; i < take; ++i) {
            out[i] = ring_[(read + i) & kRingMask];
        }
        consumed = take;
        validCount = take;
    }

    if (needFadeIn_) {
        const size_t fade = std::min(validCount, kFadeSamples);
        for (size_t i = 0; i < fade; ++i) {
            const float gain = static_cast<float>(i + 1) / static_cast<float>(fade);
            out[i] = static_cast<int16_t>(static_cast<float>(out[i]) * gain);
        }
        needFadeIn_ = false;
    } else if (didHardSkip) {
        const size_t fade = std::min(validCount, kFadeSamples);
        for (size_t i = 0; i < fade; ++i) {
            const float t = static_cast<float>(i + 1) / static_cast<float>(fade + 1);
            const float oldS = static_cast<float>(ring_[(oldRead + i) & kRingMask]);
            const float newS = static_cast<float>(out[i]);
            out[i] = static_cast<int16_t>(oldS * (1.0f - t) + newS * t);
        }
    }

    lastSample_ = out[validCount - 1];
    if (validCount < wanted) {
        const size_t remain = wanted - validCount;
        const size_t fade = std::min(remain, kFadeSamples);
        for (size_t i = 0; i < fade; ++i) {
            const float gain = static_cast<float>(fade - 1 - i) / static_cast<float>(fade);
            out[validCount + i] = static_cast<int16_t>(static_cast<float>(lastSample_) * gain);
        }
        if (fade < remain) {
            std::memset(out + validCount + fade, 0, (remain - fade) * sizeof(int16_t));
        }
        priming_ = true;
        needFadeIn_ = true;
        lastSample_ = 0;
        underrunSamples_.fetch_add(remain, std::memory_order_relaxed);
        rebufferEvents_.fetch_add(1, std::memory_order_relaxed);
    }
    readPos_.store(read + consumed, std::memory_order_release);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

} // namespace sailframe