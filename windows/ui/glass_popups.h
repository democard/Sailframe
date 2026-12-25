#pragma once
#include "window.h"
#include <windows.h>
#include <optional>
#include <string>
#include <vector>

namespace sailframe::ui {
// Moon Tide glass dropdown matching the amethyst-indigo portal aesthetic.
std::wstring show_server_menu(HWND owner, HINSTANCE instance, UINT dpi, const RECT& anchor,
                              const std::vector<ServerItem>& items,
                              const std::wstring& current_id,
                              bool* delete_requested = nullptr);

// Moon Tide glass modal dialog to add or update a custom signalling server.
std::optional<CustomServerInput> show_server_dialog(HWND owner, HINSTANCE instance, UINT dpi);

// Moon Tide glass modal confirmation dialog replacing Win32 MessageBoxW.
bool show_confirm_dialog(HWND owner, HINSTANCE instance, UINT dpi,
                         const std::wstring& title, const std::wstring& body,
                         const std::wstring& confirm_text);

// Moon Tide glass quick settings popup anchored to the top-right gear icon.
UINT show_settings_menu(HWND owner, HINSTANCE instance, UINT dpi,
                        const RECT& anchor, bool connected,
                        bool autostart_on, bool silent_on,
                        bool bypass_proxy_on);
} // namespace sailframe::ui