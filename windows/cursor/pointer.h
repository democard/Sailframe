#pragma once
#include <windows.h>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <string_view>

namespace sailframe {
// One instance per authorized session. The sender consumes the message synchronously.
class Pointer final {
public:
    using Send = std::function<bool(std::string_view channel, std::string_view json)>;

    explicit Pointer(RECT bounds) : bounds_(bounds) {}
    void remote_motion();
    void set_embedded_in_video(bool embedded);
    void poll(const Send& send);
    void publish(const CURSORINFO& info, const Send& send);

private:
    struct Icon {
        HCURSOR handle;
        int shape;
        std::string id;
        std::uint64_t content_hash = 0;
    };
    Icon icon(HCURSOR handle, const Send& send);

    RECT bounds_;
    std::deque<Icon> icons_;
    uint64_t next_id_ = 1;
    uint32_t sequence_ = 0;

    HCURSOR last_cursor_ = nullptr;
    int last_reason_ = -1;
    bool embedded_in_video_ = false;
    bool last_embedded_ = false;
    POINT last_point_{};
    bool position_pending_ = false;
    ULONGLONG sent_at_ = 0, feedback_due_ = 0, hide_due_ = 0;
};
} // namespace sailframe
