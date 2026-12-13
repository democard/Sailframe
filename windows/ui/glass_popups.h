#pragma once
#include <windows.h>
#include <string>

namespace sailframe::ui {
// Modern Harbor-glass dropdown matching the dark-teal card aesthetic.
std::wstring show_server_menu(HWND owner, HINSTANCE instance, UINT dpi,
                              const RECT& anchor, const std::wstring& current_id);

// Modern Harbor-glass modal confirmation dialog replacing Win32 MessageBoxW.
bool show_confirm_dialog(HWND owner, HINSTANCE instance, UINT dpi,
                         const std::wstring& title, const std::wstring& body,
                         const std::wstring& confirm_text);
} // namespace sailframe::ui
