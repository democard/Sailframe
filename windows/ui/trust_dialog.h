#pragma once
#include "window.h"
#include <string>

namespace sailframe::ui {
bool show_trust_dialog(HWND owner, HINSTANCE instance, UINT dpi,
                       std::wstring server, TrustManager trust);
} // namespace sailframe::ui
