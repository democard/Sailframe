#pragma once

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
} // namespace sailframe::media
