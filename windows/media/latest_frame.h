#pragma once
#include <cstdint>
#include <optional>

namespace sailframe::media {
// Do not submit before the first real desktop image. Once captured, reuse the
// immutable latest image on every paced slot, including while the desktop is still.
class LatestFrame final {
public:
    bool observe(bool captured) noexcept {
        ready_ = ready_ || captured;
        return ready_;
    }

private:
    bool ready_{};
};

// A transient texture shortage late in a call is not a five-second stall.
class CaptureStall final {
public:
    explicit CaptureStall(std::int64_t timeout_ticks) : timeout_(timeout_ticks) {}

    bool blocked(std::int64_t now) noexcept {
        if (!since_) since_ = now;
        return now - *since_ >= timeout_;
    }
    void submitted() noexcept { since_.reset(); }

private:
    const std::int64_t timeout_;
    std::optional<std::int64_t> since_;
};
} // namespace sailframe::media
