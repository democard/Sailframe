#pragma once
#include <windows.h>

namespace sailframe::input {
inline constexpr unsigned max_contacts = 10;

// The protocol tests link a recording device instead of the Win32 backend.
class Device final {
public:
    Device();
    ~Device();
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    RECT desktop() const;
    UINT send(INPUT* events, UINT count = 1);
    void move_cursor(int x, int y);
    bool supports_touch() const;
    bool touch(const POINTER_TYPE_INFO* points, UINT count);
    void cancel();

private:
    HSYNTHETICPOINTERDEVICE handle_{};
};
} // namespace sailframe::input
