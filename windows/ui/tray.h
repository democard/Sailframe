#pragma once
#include "window.h"
#include <shellapi.h>
#include <string>
#include <windows.h>

namespace sailframe::ui {
inline constexpr UINT tray_message = WM_APP + 1;
inline constexpr UINT tray_icon_id = 1;
inline constexpr UINT cmd_open = 1001;
inline constexpr UINT cmd_toggle = 1002;
inline constexpr UINT cmd_autostart = 1003;
inline constexpr UINT cmd_exit = 1004;
inline constexpr UINT cmd_configure_server = 1005;
inline constexpr UINT cmd_autostart_silent = 1007;
inline constexpr UINT cmd_send_file = 1008;
inline constexpr UINT cmd_open_downloads = 1009;
inline constexpr UINT cmd_bypass_proxy = 1010;

std::wstring server_display_name(const View& view);

class TrayIcon {
    HWND hwnd_ = nullptr;
    HINSTANCE instance_ = nullptr;
    bool added_ = false;

    NOTIFYICONDATAW make_data(UINT flags, const std::wstring& tip = {}) const;

public:
    void init(HWND hwnd, HINSTANCE instance);
    bool added() const { return added_; }
    void add(const View& view);
    void update_tip(const View& view) const;
    void notify(const std::wstring& title, const std::wstring& body) const;
    void remove();
    void force_reset() { added_ = false; }
    void show_menu(const View& view, int active_seconds) const;
};
} // namespace sailframe::ui