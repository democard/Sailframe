#pragma once
#include <windows.h>
#include <string>

namespace sailframe {
// Empty means the controller should use the semantic pointer shape instead.
std::string cursor_image(HCURSOR cursor, const std::string& id);
} // namespace sailframe
