#pragma once

#include <minirtc.h>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace sailframe::media {

// Converts interleaved float PCM frames at any channel count / sample rate into
// 48 kHz mono signed 16-bit PCM samples appended to `out`.
void mix_to_mono_int16_48k(const float* interleaved, size_t frames, int channels,
                            int sample_rate, std::vector<int16_t>& out);

// Converts interleaved signed 16-bit PCM frames into 48 kHz mono int16 samples.
void mix_int16_to_mono_48k(const int16_t* interleaved, size_t frames, int channels,
                           int sample_rate, std::vector<int16_t>& out);

// Captures desktop playback audio in 10 ms (480-sample) 48 kHz mono chunks.
// Supports optional host speaker mute with RAII restoration on unmute/exit.
class AudioCapture final {
public:
    using Send = std::function<void(const MiniRtcAudioFrame&)>;
    struct CaptureStats {
        uint64_t chunks = 0;
        uint64_t silent_packets = 0;
        uint64_t discontinuities = 0;
        uint64_t timestamp_errors = 0;
        uint64_t reconfigs = 0;
        uint64_t max_nonsilent_gap_ms = 0;
    };

    explicit AudioCapture(Send send);
    ~AudioCapture();

    AudioCapture(const AudioCapture&) = delete;
    AudioCapture& operator=(const AudioCapture&) = delete;

    void set_streaming(bool enabled);
    void set_host_muted(bool muted);
    bool streaming() const;
    bool host_muted() const;
    void stop();
    CaptureStats take_stats() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sailframe::media
