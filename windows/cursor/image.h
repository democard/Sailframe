#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

namespace sailframe {
struct CursorBitmap {
    std::string payload;
    std::uint64_t content_hash = 0;
};

// Empty payload means the controller should use the semantic pointer shape instead.
CursorBitmap cursor_bitmap(HCURSOR cursor, const std::string& id);
std::string cursor_image(HCURSOR cursor, const std::string& id);
} // namespace sailframe
