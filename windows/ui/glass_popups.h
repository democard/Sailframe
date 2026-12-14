#pragma once
#include "window.h"
#include <windows.h>
#include <optional>
#include <string>
#include <vector>

namespace sailframe::ui {
// Modern Harbor-glass dropdown matching the dark-teal card aesthetic.
std::wstring show_server_menu(HWND owner, HINSTANCE instance, UINT dpi, const RECT& anchor,
                              const std::vector<ServerItem>& items,
                              const std::wstring& current_id,
                              bool* delete_requested = nullptr);

// Harbor-glass modal dialog to add or update a custom signalling server.
std::optional<CustomServerInput> show_server_dialog(HWND owner, HINSTANCE instance, UINT dpi);

// Modern Harbor-glass modal confirmation dialog replacing Win32 MessageBoxW.
bool show_confirm_dialog(HWND owner, HINSTANCE instance, UINT dpi,
                         const std::wstring& title, const std::wstring& body,
                         const std::wstring& confirm_text);
} // namespace sailframe::ui
