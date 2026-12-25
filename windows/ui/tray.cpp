#include "tray.h"
#include "autostart.h"
#include "panel.h"
#include <cwchar>

namespace sailframe::ui {
namespace {
std::wstring phase_summary(const View& view, int active_seconds, bool for_menu) {
    const std::wstring prefix = for_menu ? L"状态：" : L"Sailframe · ";
    switch (view.phase) {
    case Phase::waiting: {
        const auto name = server_display_name(view);
        if (name.empty()) return prefix + L"等待设备连接";
        return for_menu ? prefix + L"等待连接 · " + name : prefix + L"等待连接 (" + name + L")";
    }
    case Phase::active: {
        std::wstring text = prefix;
        text += view.route.empty() ? (for_menu ? L"远控中" : L"远程控制中") : view.route;
        if (view.rtt >= 0) {
            text += for_menu ? L" · " + std::to_wstring(view.rtt) + L" ms"
                             : L" (" + std::to_wstring(view.rtt) + L" ms)";
        }
        if (for_menu && active_seconds >= 0) text += L" · " + format_elapsed(active_seconds);
        return text;
    }
    case Phase::request: return prefix + L"有新的连接请求";
    case Phase::starting: return prefix + L"正在连接服务器";
    case Phase::stopping: return prefix + L"正在断开";
    case Phase::error: return prefix + L"连接失败";
    case Phase::idle:
        return view.server_id.empty() ? prefix + L"未配置服务器" : prefix + L"已暂停等待";
    }
    return for_menu ? L"状态：未知" : L"Sailframe";
}
} // namespace

std::wstring server_display_name(const View& view) {
    if (!view.server_name.empty()) return view.server_name;
    if (!view.server.empty()) return view.server;
    return {};
}

NOTIFYICONDATAW TrayIcon::make_data(UINT flags, const std::wstring& tip) const {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = hwnd_;
    data.uID = tray_icon_id;
    data.uFlags = flags;
    if (flags & NIF_MESSAGE) data.uCallbackMessage = tray_message;
    if (flags & NIF_ICON) data.hIcon = LoadIcon(instance_, MAKEINTRESOURCE(101));
    if (flags & NIF_TIP) wcsncpy_s(data.szTip, tip.c_str(), _TRUNCATE);
    return data;
}

void TrayIcon::init(HWND hwnd, HINSTANCE instance) {
    hwnd_ = hwnd;
    instance_ = instance;
}

void TrayIcon::add(const View& view) {
    if (added_ || !hwnd_) return;
    NOTIFYICONDATAW data = make_data(NIF_MESSAGE | NIF_ICON | NIF_TIP, phase_summary(view, -1, false));
    added_ = Shell_NotifyIconW(NIM_ADD, &data) || Shell_NotifyIconW(NIM_MODIFY, &data);
}

void TrayIcon::update_tip(const View& view) const {
    if (!added_ || !hwnd_) return;
    NOTIFYICONDATAW data = make_data(NIF_TIP, phase_summary(view, -1, false));
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

void TrayIcon::notify(const std::wstring& title, const std::wstring& body) const {
    if (!added_ || !hwnd_) return;
    NOTIFYICONDATAW data = make_data(NIF_INFO);
    data.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(data.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(data.szInfo, body.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

void TrayIcon::remove() {
    if (!added_ || !hwnd_) return;
    NOTIFYICONDATAW data = make_data(0);
    Shell_NotifyIconW(NIM_DELETE, &data);
    added_ = false;
}

void TrayIcon::show_menu(const View& view, int active_seconds) const {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING | MF_GRAYED | MF_DISABLED, 0,
                phase_summary(view, active_seconds, true).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, cmd_open, L"打开 Sailframe");
    SetMenuDefaultItem(menu, cmd_open, FALSE);

    const wchar_t* toggle_label = L"暂停等待";
    UINT toggle_flags = MF_STRING;
    switch (view.phase) {
    case Phase::active: toggle_label = L"断开连接"; break;
    case Phase::idle:
    case Phase::error: toggle_label = L"允许连接"; break;
    case Phase::stopping:
        toggle_label = L"正在断开…";
        toggle_flags |= MF_GRAYED;
        break;
    default: toggle_label = L"暂停等待"; break;
    }
    AppendMenuW(menu, toggle_flags, cmd_toggle, toggle_label);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (view.phase == Phase::active ? 0 : MF_GRAYED),
                cmd_send_file, L"发送文件到设备…");
    AppendMenuW(menu, MF_STRING, cmd_open_downloads, L"打开文件接收目录");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, cmd_configure_server, L"配置/切换服务器…");
    const bool auto_on = autostart_enabled();
    AppendMenuW(menu, MF_STRING | (auto_on ? MF_CHECKED : MF_UNCHECKED),
                cmd_autostart, L"开机自启");
    AppendMenuW(menu, MF_STRING | (autostart_silent() ? MF_CHECKED : MF_UNCHECKED),
                cmd_autostart_silent, L"开机静默启动");
    AppendMenuW(menu, MF_STRING | (bypass_proxy_enabled() ? MF_CHECKED : MF_UNCHECKED),
                cmd_bypass_proxy, L"绕过代理（直连物理网卡）");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, cmd_exit, L"退出 Sailframe");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}
} // namespace sailframe::ui