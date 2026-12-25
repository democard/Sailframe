#include "autostart.h"
#include "backdrop.h"
#include "glass_popups.h"
#include "panel.h"
#include "theme.h"
#include "tray.h"
#include "trust_dialog.h"
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <windowsx.h>
#include <wtsapi32.h>
#include <algorithm>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <tuple>
#include <vector>

namespace sailframe::ui {
using namespace Gdiplus;
namespace {
constexpr wchar_t class_name[] = L"Sailframe.Host";
constexpr DWORD style = WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN;
constexpr int cap_btn_y = 14, cap_btn_s = 32, cap_set_x = width - 122,
              cap_min_x = width - 84, cap_close_x = width - 46;
constexpr UINT_PTR refresh_timer = 1, feedback_timer = 2, privacy_timer = 3, video_timer = 4;
constexpr int kDisconnectHotkeyId = 2;
constexpr Control controls[] = {copy_id, reveal, decline, primary, clear_trust, server_select};

bool changed(const View& a, const View& b) {
    auto snapshot = [](const View& v) {
        return std::tie(v.phase, v.server, v.server_id, v.server_name, v.id, v.password, v.remote,
                        v.route, v.message, v.rtt, v.fps, v.trustable);
    };
    return snapshot(a) != snapshot(b);
}

void scrub(std::wstring& text) {
    if (!text.empty()) SecureZeroMemory(text.data(), text.size() * sizeof(wchar_t));
    text.clear();
}

bool copy_text(HWND owner, const std::wstring& text) {
    if (text.empty() || !OpenClipboard(owner)) return false;
    auto size = (text.size() + 1) * sizeof(wchar_t);
    auto mem = GlobalAlloc(GMEM_MOVEABLE, size);
    bool success = false;
    if (auto* data = mem ? GlobalLock(mem) : nullptr) {
        CopyMemory(data, text.c_str(), size);
        GlobalUnlock(mem);
        success = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, mem);
    }
    if (!success && mem) GlobalFree(mem);
    CloseClipboard();
    return success;
}

// Keep native BUTTON behavior for keyboard users, focus, and screen readers.
LRESULT CALLBACK button_proc(HWND button, UINT msg, WPARAM w, LPARAM l,
                             UINT_PTR id, DWORD_PTR ref_data) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_SETCURSOR:
        SetCursor(LoadCursor(nullptr, IDC_HAND));
        return TRUE;
    case WM_LBUTTONDOWN:
        if (auto* keyboard_focus = reinterpret_cast<bool*>(ref_data))
            *keyboard_focus = false;
        break;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track), TME_QUERY, button, 0};
        TrackMouseEvent(&track);
        if (!(track.dwFlags & TME_LEAVE)) {
            track = {sizeof(track), TME_LEAVE, button, 0};
            TrackMouseEvent(&track);
            InvalidateRect(button, nullptr, FALSE);
        }
        break;
    }
    case WM_MOUSELEAVE:
        InvalidateRect(button, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(button, button_proc, id);
        break;
    }
    return DefSubclassProc(button, msg, w, l);
}

class Window {
    HWND hwnd_{};
    HINSTANCE instance_{};
    UINT dpi_ = 96;
    UINT taskbar_created_ = 0;
    bool start_hidden_ = false;
    bool quitting_ = false;
    bool keyboard_focus_ = false;
    bool video_running_ = false;
    bool modal_open_ = false;
    bool moving_ = false;
    bool dragging_ = false;
    bool mouse_tracked_ = false;
    bool disconnect_hotkey_ = false;
    int cap_hover_ = 0;
    int cap_press_ = 0;
    POINT drag_start_screen_{};
    POINT drag_start_win_{};
    ULONGLONG active_since_ = 0;
    ULONGLONG orbit_ms_ = 0;
    ULONGLONG orbit_last_tick_ = 0;
    ULONGLONG last_tray_retry_ = 0;
    std::function<View()> poll_;
    std::function<bool(Action)> act_;
    TrustManager trust_;
    FileActions files_;
    ServerManager servers_;
    uint64_t last_notice_seq_ = 0;
    Panel panel_;
    TrayIcon tray_;
    mutable Backdrop backdrop_;
    mutable theme::DibSurface frame_dib_;
    mutable theme::DibSurface button_dib_;

    struct ModalGuard {
        Window& owner;
        explicit ModalGuard(Window& w) : owner(w) {
            owner.modal_open_ = true;
            owner.sync_video_timer();
        }
        ~ModalGuard() {
            owner.modal_open_ = false;
            owner.sync_video_timer();
        }
    };

    int px(int n) const { return MulDiv(n, dpi_, 96); }

    RECT caption_rect() const {
        return {px(cap_set_x - 4), px(cap_btn_y - 4), px(width), px(cap_btn_y + cap_btn_s + 4)};
    }

    void invalidate_hit(int kind) const {
        if (kind != 0) {
            const RECT cr = caption_rect();
            InvalidateRect(hwnd_, &cr, FALSE);
        }
    }

    int cap_hit(int client_x, int client_y) const {
        const int lx = MulDiv(client_x, 96, dpi_);
        const int ly = MulDiv(client_y, 96, dpi_);
        if (ly >= cap_btn_y && ly < cap_btn_y + cap_btn_s) {
            if (lx >= cap_set_x && lx < cap_set_x + cap_btn_s) return 4;
            if (lx >= cap_min_x && lx < cap_min_x + cap_btn_s) return 1;
            if (lx >= cap_close_x && lx < cap_close_x + cap_btn_s) return 2;
        }
        return 0;
    }

    void paint_caption(Graphics& g) const {
        auto draw_btn = [&](int kind, int x) {
            const bool hov = cap_hover_ == kind;
            const bool prs = cap_press_ == kind;
            if (hov || prs) {
                const ARGB fill = kind == 2
                        ? (prs ? 0xc0982e28 : 0x96c04038)
                        : (prs ? 0x42d4a574 : 0x28d4a574);
                theme::box(g, float(x), float(cap_btn_y), float(cap_btn_s), float(cap_btn_s), 9.f, fill);
            }
            Pen pen(hov || prs ? theme::white : 0xcce1d4d9, 1.5f);
            pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            const float cx = float(x) + cap_btn_s / 2.f;
            const float cy = float(cap_btn_y) + cap_btn_s / 2.f;
            if (kind == 1) {
                g.DrawLine(&pen, cx - 5.5f, cy, cx + 5.5f, cy);
            } else if (kind == 4) {
                g.DrawEllipse(&pen, cx - 3.6f, cy - 3.6f, 7.2f, 7.2f);
                g.DrawLine(&pen, cx, cy - 6.2f, cx, cy - 4.5f);
                g.DrawLine(&pen, cx, cy + 4.5f, cx, cy + 6.2f);
                g.DrawLine(&pen, cx - 6.2f, cy, cx - 4.5f, cy);
                g.DrawLine(&pen, cx + 4.5f, cy, cx + 6.2f, cy);
                g.DrawLine(&pen, cx - 4.4f, cy - 4.4f, cx - 3.2f, cy - 3.2f);
                g.DrawLine(&pen, cx + 3.2f, cy + 3.2f, cx + 4.4f, cy + 4.4f);
                g.DrawLine(&pen, cx + 4.4f, cy - 4.4f, cx + 3.2f, cy - 3.2f);
                g.DrawLine(&pen, cx - 3.2f, cy + 3.2f, cx - 4.4f, cy + 4.4f);
            } else {
                theme::draw_close_x(g, cx, cy, 4.8f, hov || prs ? theme::white : 0xcce1d4d9, 1.5f);
            }
        };
        draw_btn(4, cap_set_x);
        draw_btn(1, cap_min_x);
        draw_btn(2, cap_close_x);
    }

    void sync_video_timer() {
        if (!hwnd_) return;
        const bool want = backdrop_.can_animate() && IsWindowVisible(hwnd_) &&
                          !IsIconic(hwnd_) && !modal_open_ && !moving_ && !dragging_ &&
                          panel_.view.phase != Phase::active;
        if (want && !video_running_) {
            orbit_last_tick_ = GetTickCount64();
            if (SetTimer(hwnd_, video_timer, 40, nullptr)) video_running_ = true;
        } else if (!want && video_running_) {
            KillTimer(hwnd_, video_timer);
            video_running_ = false;
            orbit_last_tick_ = 0;
        }
        if (IsIconic(hwnd_) || panel_.view.phase == Phase::active) {
            backdrop_.release_video();
        }
    }

    void sync_disconnect_hotkey() {
        if (!hwnd_) return;
        const bool want = panel_.view.phase == Phase::active && !quitting_;
        if (want && !disconnect_hotkey_) {
            disconnect_hotkey_ = RegisterHotKey(
                hwnd_, kDisconnectHotkeyId, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'D') != FALSE;
        } else if (!want && disconnect_hotkey_) {
            UnregisterHotKey(hwnd_, kDisconnectHotkeyId);
            disconnect_hotkey_ = false;
        }
    }

    void show_window() {
        if (!hwnd_ || quitting_) return;
        // A show request can arrive during WM_CREATE, before run() applies --tray.
        start_hidden_ = false;
        ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOWNORMAL);
        SetForegroundWindow(hwnd_);
        sync_video_timer();
    }

    void hide_to_tray() {
        if (!hwnd_) return;
        panel_.visible = false;
        KillTimer(hwnd_, privacy_timer);
        ShowWindow(hwnd_, SW_HIDE);
        sync_video_timer();
        backdrop_.trim_surfaces();
        frame_dib_.reset();
        button_dib_.reset();
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    }

    void arrange_buttons() const {
        for (auto id : controls) {
            auto rect = panel_.bounds(id);
            MoveWindow(GetDlgItem(hwnd_, id), px(rect.left), px(rect.top),
                       px(rect.right) - px(rect.left), px(rect.bottom) - px(rect.top), FALSE);
        }
    }

    void position(UINT dpi, int x = CW_USEDEFAULT, int y = CW_USEDEFAULT,
                  const RECT* suggested = nullptr) {
        const bool center = x == CW_USEDEFAULT;
        POINT at = center ? POINT{} : POINT{x, y};
        MONITORINFO monitor{sizeof(monitor)};
        HMONITOR target = suggested
            ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST)
            : MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST);
        GetMonitorInfo(target, &monitor);
        const RECT& work = monitor.rcWork;
        RECT frame{};
        AdjustWindowRectExForDpi(&frame, style, FALSE, 0, dpi);
        const int border_x = frame.right - frame.left, border_y = frame.bottom - frame.top;
        const int available_x = work.right - work.left - border_x;
        const int available_y = work.bottom - work.top - border_y;
        dpi_ = std::clamp(std::min(available_x * 96 / width, available_y * 96 / height),
                          72, int(dpi));
        int w = px(width) + border_x, h = px(height) + border_y;
        if (center) {
            x = work.left + (available_x - px(width)) / 2;
            y = work.top + (available_y - px(height)) / 2;
        }
        SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
        arrange_buttons();
    }

    void refresh_buttons() const {
        for (auto id : controls) {
            HWND button = GetDlgItem(hwnd_, id);
            const auto* text = panel_.caption(id);
            if (text) {
                SetWindowText(button, text);
                ShowWindow(button, SW_SHOWNOACTIVATE);
                InvalidateRect(button, nullptr, FALSE);
            } else {
                ShowWindow(button, SW_HIDE);
            }
        }
    }

    void redraw(bool controls_changed = true) const {
        if (controls_changed) refresh_buttons();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void update(bool initial = false) {
        auto next = poll_();
        if (next.notice_seq != 0 && next.notice_seq != last_notice_seq_) {
            last_notice_seq_ = next.notice_seq;
            tray_.notify(next.notice_title, next.notice_body);
        }
        if (next.phase != Phase::waiting) scrub(next.password);
        if (next.phase == Phase::active) {
            if (!active_since_) active_since_ = GetTickCount64();
        } else {
            active_since_ = 0;
        }
        const int next_sec = (next.phase == Phase::active && active_since_)
                ? int((GetTickCount64() - active_since_) / 1000) : -1;
        const bool view_changed = changed(next, panel_.view);
        if (!initial && !view_changed && next_sec == panel_.active_seconds) {
            scrub(next.password);
            return;
        }
        const auto prior = panel_.view.phase;
        const bool transition = initial || prior != next.phase;
        const bool tip_changed = transition ||
                (next.phase == Phase::active &&
                 (next.route != panel_.view.route || next.rtt != panel_.view.rtt)) ||
                next.server_id != panel_.view.server_id;
        bool changed_controls = transition || next.password != panel_.view.password ||
                next.server_id != panel_.view.server_id || next.server != panel_.view.server;
        if (changed_controls) {
            panel_.visible = false;
            panel_.feedback = Feedback::none;
            KillTimer(hwnd_, privacy_timer);
            KillTimer(hwnd_, feedback_timer);
        }
        scrub(panel_.view.password);
        panel_.view = std::move(next);
        panel_.active_seconds = next_sec;
        if (transition) {
            if (IsChild(hwnd_, GetFocus())) SetFocus(hwnd_);
            if (IsChild(hwnd_, GetCapture())) ReleaseCapture();
            arrange_buttons();
            sync_video_timer();
            sync_disconnect_hotkey();
        }
        if (tip_changed) tray_.update_tip(panel_.view);
        redraw(changed_controls);
        if (transition && panel_.view.phase == Phase::request) {
            show_window();
            FLASHWINFO blink{sizeof(blink), hwnd_, FLASHW_TRAY, 4, 0};
            FlashWindowEx(&blink);
        }
    }

    void switch_server(const ServerItem& item) {
        if (!servers_.select || panel_.view.server_id == item.id) return;
        if (panel_.view.phase == Phase::active || panel_.view.phase == Phase::request) {
            ModalGuard modal(*this);
            const bool ok = show_confirm_dialog(
                hwnd_, instance_, dpi_, L"切换服务器",
                std::wstring(L"切换后会断开当前连接，确定切换到") + item.name + L"吗？",
                L"切换");
            if (!ok) return;
        }
        servers_.select(item.id);
    }

    void configure_custom_server() {
        if (!servers_.save_custom) return;
        std::optional<CustomServerInput> input;
        {
            ModalGuard modal(*this);
            input = show_server_dialog(hwnd_, instance_, dpi_);
        }
        if (!input) return;
        if (panel_.view.phase == Phase::active || panel_.view.phase == Phase::request) {
            ModalGuard modal(*this);
            const std::wstring label = input->name.empty() ? std::wstring(input->host.begin(), input->host.end()) : input->name;
            const bool ok = show_confirm_dialog(
                hwnd_, instance_, dpi_, L"切换服务器",
                std::wstring(L"保存后会断开当前连接，确定切换到") + label + L"吗？",
                L"保存");
            if (!ok) return;
        }
        servers_.save_custom(*input);
    }

    void open_settings_popup() {
        POINT tl{px(cap_set_x), px(cap_btn_y)};
        POINT br{px(cap_set_x + cap_btn_s), px(cap_btn_y + cap_btn_s)};
        ClientToScreen(hwnd_, &tl);
        ClientToScreen(hwnd_, &br);
        UINT cmd = 0;
        {
            ModalGuard modal(*this);
            cmd = show_settings_menu(hwnd_, instance_, dpi_, {tl.x, tl.y, br.x, br.y},
                                     panel_.view.phase == Phase::active,
                                     autostart_enabled(), autostart_silent(),
                                     bypass_proxy_enabled());
        }
        if (cmd != 0) SendMessageW(hwnd_, WM_COMMAND, cmd, 0);
    }

    void pick_and_send_files() {
        if (panel_.view.phase != Phase::active || !files_.send_files) return;
        std::vector<wchar_t> buffer(32768, L'\0');
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd_;
        ofn.lpstrFilter = L"所有文件\0*.*\0";
        ofn.lpstrFile = buffer.data();
        ofn.nMaxFile = static_cast<DWORD>(buffer.size());
        ofn.lpstrTitle = L"选择要发送到设备的文件";
        ofn.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        bool ok = false;
        {
            ModalGuard modal(*this);
            ok = GetOpenFileNameW(&ofn) != FALSE;
        }
        if (!ok) return;
        std::vector<std::wstring> selected;
        const wchar_t* p = buffer.data();
        const std::wstring first = p;
        p += first.size() + 1;
        if (*p == L'\0') {
            selected.push_back(first);
        } else {
            const std::filesystem::path dir(first);
            while (*p) {
                const std::wstring name = p;
                selected.push_back((dir / name).wstring());
                p += name.size() + 1;
            }
        }
        if (!selected.empty()) files_.send_files(std::move(selected));
    }

    void select_server() {
        const auto items = servers_.list ? servers_.list() : std::vector<ServerItem>{};
        if (items.empty()) {
            configure_custom_server();
            return;
        }
        RECT area{};
        GetWindowRect(GetDlgItem(hwnd_, server_select), &area);
        std::wstring picked;
        bool delete_req = false;
        {
            ModalGuard modal(*this);
            picked = show_server_menu(hwnd_, instance_, dpi_, area, items, panel_.view.server_id, &delete_req);
        }
        if (picked.empty()) return;
        if (picked == L"__add__") {
            configure_custom_server();
            return;
        }
        if (delete_req) {
            if (servers_.remove_custom) servers_.remove_custom(picked);
            return;
        }
        for (const auto& item : items) {
            if (item.id == picked) {
                switch_server(item);
                break;
            }
        }
    }

    void click(Control id) {
        if (!panel_.caption(id)) return;
        switch (id) {
        case copy_id:
            panel_.feedback = copy_text(hwnd_, panel_.view.id) ? Feedback::copied : Feedback::failed;
            SetTimer(hwnd_, feedback_timer, 1800, nullptr);
            redraw();
            break;
        case reveal:
            panel_.visible = !panel_.visible;
            if (panel_.visible) SetTimer(hwnd_, privacy_timer, 30000, nullptr);
            else KillTimer(hwnd_, privacy_timer);
            redraw();
            break;
        case decline:
            act_(Action::reject);
            break;
        case primary:
            switch (panel_.view.phase) {
            case Phase::idle:
            case Phase::error:
                act_(Action::start);
                break;
            case Phase::request: act_(Action::accept); break;
            default:
                act_(Action::stop);
                break;
            }
            break;
        case clear_trust:
            if (trust_.list && trust_.remove) {
                bool removed = false;
                {
                    ModalGuard modal(*this);
                    removed = show_trust_dialog(hwnd_, instance_, dpi_,
                                                server_display_name(panel_.view), trust_);
                }
                if (removed) {
                    panel_.feedback = Feedback::trust_cleared;
                    SetTimer(hwnd_, feedback_timer, 1800, nullptr);
                    redraw();
                }
            } else {
                panel_.feedback = act_(Action::clear_trust)
                        ? Feedback::trust_cleared : Feedback::trust_failed;
                SetTimer(hwnd_, feedback_timer, 1800, nullptr);
                redraw();
            }
            break;
        case server_select:
            select_server();
            break;
        }
    }

    void paint_button(const DRAWITEMSTRUCT& item) const {
        backdrop_.ensure(dpi_, panel_);
        if (!backdrop_.dc()) return;
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(item.hwndItem, &pt);
        const auto& r = item.rcItem;
        const int w = r.right - r.left, h = r.bottom - r.top;
        if (w <= 0 || h <= 0 || !button_dib_.ensure(w, h, PixelFormat32bppRGB)) return;
        RECT pos{0, 0, w, h};
        MapWindowPoints(item.hwndItem, hwnd_, reinterpret_cast<POINT*>(&pos), 2);
        BitBlt(button_dib_.dc, 0, 0, w, h, backdrop_.dc(), pos.left, pos.top, SRCCOPY);
        {
            Graphics g(button_dib_.gdi.get());
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            g.ScaleTransform(dpi_ / 96.f, dpi_ / 96.f);
            panel_.button(g, Control(item.CtlID), PtInRect(&r, pt), item.itemState & ODS_SELECTED,
                          keyboard_focus_ && (item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT));
        }
        BitBlt(item.hDC, 0, 0, w, h, button_dib_.dc, 0, 0, SRCCOPY);
    }

    void paint_window(HDC dc) const {
        backdrop_.ensure(dpi_, panel_);
        const int pw = backdrop_.pixel_width(), ph = backdrop_.pixel_height();
        if (!backdrop_.dc() || !frame_dib_.ensure(pw, ph, PixelFormat32bppRGB)) return;
        BitBlt(frame_dib_.dc, 0, 0, pw, ph, backdrop_.dc(), 0, 0, SRCCOPY);
        {
            Graphics g(frame_dib_.gdi.get());
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            g.ScaleTransform(dpi_ / 96.f, dpi_ / 96.f);
            panel_.paint(g);
            paint_caption(g);
        }
        BitBlt(dc, 0, 0, pw, ph, frame_dib_.dc, 0, 0, SRCCOPY);
        RECT cr{};
        if (GetClientRect(hwnd_, &cr) && (cr.right > pw || cr.bottom > ph)) {
            HBRUSH fill = CreateSolidBrush(RGB(0x1A, 0x1A, 0x3E));
            if (cr.right > pw) {
                RECT right_strip{pw, 0, cr.right, cr.bottom};
                FillRect(dc, &right_strip, fill);
            }
            if (cr.bottom > ph) {
                RECT bottom_strip{0, ph, std::min(pw, int(cr.right)), cr.bottom};
                FillRect(dc, &bottom_strip, fill);
            }
            DeleteObject(fill);
        }
    }

    LRESULT message(UINT msg, WPARAM w, LPARAM l) {
        switch (msg) {
        case WM_CREATE: {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd_, 20, &dark, sizeof(dark));
            DWORD corner = 2;
            DwmSetWindowAttribute(hwnd_, 33, &corner, sizeof(corner));
            COLORREF border = RGB(0x4A, 0x3F, 0x6B);
            DwmSetWindowAttribute(hwnd_, 34, &border, sizeof(border));
            for (auto id : controls) {
                HWND b = CreateWindow(L"BUTTON", L"", WS_CHILD | BS_OWNERDRAW | WS_TABSTOP,
                                      0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(INT_PTR(id)),
                                      GetModuleHandle(nullptr), nullptr);
                if (!b || !SetWindowSubclass(b, button_proc, 0, reinterpret_cast<DWORD_PTR>(&keyboard_focus_)))
                    return -1;
            }
            position(GetDpiForWindow(hwnd_));
            if (!WTSRegisterSessionNotification(hwnd_, NOTIFY_FOR_THIS_SESSION)) {
                MessageBox(nullptr, L"无法监听 Windows 锁屏和用户切换，未开启远程访问。",
                           L"Sailframe", MB_ICONERROR);
                return -1;
            }
            update(true);
            taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");
            ChangeWindowMessageFilterEx(hwnd_, show_window_message, MSGFLT_ALLOW, nullptr);
            if (taskbar_created_) {
                ChangeWindowMessageFilterEx(hwnd_, taskbar_created_, MSGFLT_ALLOW, nullptr);
            }
            migrate_autostart_if_needed();
            DragAcceptFiles(hwnd_, TRUE);
            tray_.init(hwnd_, instance_);
            tray_.add(panel_.view);
            return SetTimer(hwnd_, refresh_timer, 130, nullptr) ? 0 : -1;
        }
        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(w);
            const UINT count = DragQueryFileW(drop, 0xffffffffu, nullptr, 0);
            std::vector<std::wstring> paths;
            for (UINT i = 0; i < count; ++i) {
                const UINT len = DragQueryFileW(drop, i, nullptr, 0);
                if (!len) continue;
                std::wstring path(len, L'\0');
                if (DragQueryFileW(drop, i, path.data(), len + 1) == len) {
                    std::error_code ec;
                    if (std::filesystem::is_regular_file(path, ec)) paths.push_back(std::move(path));
                }
            }
            DragFinish(drop);
            if (!paths.empty() && panel_.view.phase == Phase::active && files_.send_files) {
                files_.send_files(std::move(paths));
            } else if (!paths.empty()) {
                tray_.notify(L"无法发送文件", L"请先等待设备建立连接");
            }
            return 0;
        }
        case WM_NCACTIVATE:
            return TRUE;
        case WM_NCPAINT:
            return 0;
        case WM_CTLCOLORBTN:
            return reinterpret_cast<LRESULT>(GetStockObject(NULL_BRUSH));
        case WM_ENTERSIZEMOVE:
            moving_ = true;
            sync_video_timer();
            return 0;
        case WM_EXITSIZEMOVE:
            moving_ = false;
            sync_video_timer();
            return 0;
        case WM_NCHITTEST:
            return HTCLIENT;
        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT && cap_hover_ != 0) {
                SetCursor(LoadCursor(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE: {
            if (dragging_) {
                POINT screen_pt{};
                GetCursorPos(&screen_pt);
                const int nx = drag_start_win_.x + (screen_pt.x - drag_start_screen_.x);
                const int ny = drag_start_win_.y + (screen_pt.y - drag_start_screen_.y);
                SetWindowPos(hwnd_, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            const int h = cap_hit(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            if (h != cap_hover_) {
                const int prev = cap_hover_;
                cap_hover_ = h;
                invalidate_hit(prev);
                invalidate_hit(h);
            }
            if (!mouse_tracked_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
                mouse_tracked_ = TrackMouseEvent(&tme) != FALSE;
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            mouse_tracked_ = false;
            if (cap_hover_ != 0) {
                const int prev = cap_hover_;
                cap_hover_ = 0;
                invalidate_hit(prev);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            const int h = cap_hit(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            if (h != 0) {
                cap_press_ = h;
                SetCapture(hwnd_);
                invalidate_hit(h);
                return 0;
            }
            POINT screen_pt{};
            GetCursorPos(&screen_pt);
            RECT wr{};
            GetWindowRect(hwnd_, &wr);
            dragging_ = true;
            drag_start_screen_ = screen_pt;
            drag_start_win_ = {wr.left, wr.top};
            sync_video_timer();
            SetCapture(hwnd_);
            return 0;
        }
        case WM_LBUTTONUP:
            if (dragging_) {
                dragging_ = false;
                if (GetCapture() == hwnd_) ReleaseCapture();
                sync_video_timer();
                return 0;
            }
            if (cap_press_ != 0) {
                const int p = cap_press_;
                cap_press_ = 0;
                if (GetCapture() == hwnd_) ReleaseCapture();
                const int h = cap_hit(GET_X_LPARAM(l), GET_Y_LPARAM(l));
                invalidate_hit(p);
                if (p == h) {
                    if (h == 1) ShowWindow(hwnd_, SW_MINIMIZE);
                    else if (h == 2) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                    else if (h == 4) open_settings_popup();
                }
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            if (dragging_) {
                dragging_ = false;
                sync_video_timer();
            }
            if (cap_press_ != 0) {
                const int prev = cap_press_;
                cap_press_ = 0;
                invalidate_hit(prev);
            }
            return 0;
        case WM_CLOSE:
            if (!quitting_ && tray_.added()) {
                hide_to_tray();
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_ENDSESSION:
            if (w) {
                quitting_ = true;
                act_(Action::stop);
                tray_.remove();
            }
            return 0;
        case show_window_message:
            show_window();
            if (!quitting_ && GetForegroundWindow() != hwnd_) {
                FLASHWINFO blink{sizeof(blink), hwnd_, FLASHW_TRAY, 4, 0};
                FlashWindowEx(&blink);
            }
            return 0;
        case tray_message:
            switch (LOWORD(l)) {
            case WM_LBUTTONUP:
            case WM_LBUTTONDBLCLK:
                show_window();
                return 0;
            case WM_RBUTTONUP:
            case WM_CONTEXTMENU:
                tray_.show_menu(panel_.view, panel_.active_seconds);
                return 0;
            }
            return 0;
        case WM_DPICHANGED: {
            auto* area = reinterpret_cast<RECT*>(l);
            position(HIWORD(w), area->left, area->top, area);
            InvalidateRect(hwnd_, nullptr, FALSE);
            redraw();
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(w) == WA_INACTIVE && panel_.visible) {
                panel_.visible = false;
                KillTimer(hwnd_, privacy_timer);
                redraw();
            }
            break;
        case WM_TIMER:
            if (w == refresh_timer) {
                if (!tray_.added() && !quitting_) {
                    const ULONGLONG now = GetTickCount64();
                    if (last_tray_retry_ == 0 || now - last_tray_retry_ >= 1000) {
                        last_tray_retry_ = now;
                        tray_.add(panel_.view);
                    }
                }
                update();
            } else if (w == video_timer) {
                if (!IsIconic(hwnd_) && IsWindowVisible(hwnd_) && !modal_open_ &&
                    !moving_ && !dragging_ && panel_.view.phase != Phase::active &&
                    backdrop_.advance_frame(dpi_, panel_)) {
                    const ULONGLONG now = GetTickCount64();
                    if (orbit_last_tick_ && now >= orbit_last_tick_) orbit_ms_ += now - orbit_last_tick_;
                    orbit_last_tick_ = now;
                    panel_.orbit_phase = double(orbit_ms_ % 24000ULL) / 24000.0;
                    RedrawWindow(hwnd_, nullptr, nullptr,
                                 RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN | RDW_NOERASE);
                } else {
                    sync_video_timer();
                }
            } else {
                KillTimer(hwnd_, w);
                if (w == feedback_timer) panel_.feedback = Feedback::none;
                if (w == privacy_timer) panel_.visible = false;
                redraw();
            }
            return 0;
        case WM_SIZE:
        case WM_SHOWWINDOW:
            sync_video_timer();
            break;
        case WM_COMMAND:
            if (l == 0) {
                switch (LOWORD(w)) {
                case cmd_open: show_window(); break;
                case cmd_toggle:
                    if (panel_.view.phase == Phase::idle || panel_.view.phase == Phase::error) {
                        act_(Action::start);
                    } else if (panel_.view.phase != Phase::stopping) {
                        act_(Action::stop);
                    }
                    break;
                case cmd_autostart: set_autostart(!autostart_enabled()); break;
                case cmd_autostart_silent: set_autostart_silent(!autostart_silent()); break;
                case cmd_bypass_proxy: act_(Action::toggle_bypass_proxy); break;
                case cmd_send_file: pick_and_send_files(); break;
                case cmd_open_downloads: if (files_.open_downloads) files_.open_downloads(); break;
                case cmd_configure_server: show_window(); select_server(); break;
                case cmd_exit:
                    quitting_ = true;
                    DestroyWindow(hwnd_);
                    break;
                }
            } else if (HIWORD(w) == BN_CLICKED) {
                click(Control(LOWORD(w)));
                if (!keyboard_focus_ && hwnd_ && IsWindow(hwnd_)) SetFocus(hwnd_);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd_, &ps);
            paint_window(dc);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_PRINTCLIENT:
            paint_window(reinterpret_cast<HDC>(w));
            return 0;
        case WM_DRAWITEM:
            paint_button(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
            return TRUE;
        case WM_WTSSESSION_CHANGE:
            if (w == WTS_SESSION_LOCK) {
                act_(Action::session_lock);
            } else if (w == WTS_CONSOLE_DISCONNECT || w == WTS_REMOTE_DISCONNECT ||
                       w == WTS_SESSION_LOGOFF) {
                act_(Action::stop);
            } else if (w == WTS_SESSION_UNLOCK) {
                act_(Action::session_unlock);
            }
            return 0;
        case WM_HOTKEY:
            if (w == kDisconnectHotkeyId && panel_.view.phase == Phase::active) {
                act_(Action::stop);
                tray_.notify(L"已断开远程连接", L"已通过快捷键 Ctrl+Alt+Shift+D 断开");
                return 0;
            }
            break;
        case WM_POWERBROADCAST:
            if (w == PBT_APMSUSPEND) {
                act_(Action::stop);
            }
            return TRUE;
        case WM_DESTROY:
            KillTimer(hwnd_, refresh_timer);
            KillTimer(hwnd_, feedback_timer);
            KillTimer(hwnd_, privacy_timer);
            if (video_running_) {
                KillTimer(hwnd_, video_timer);
                video_running_ = false;
            }
            if (disconnect_hotkey_) {
                UnregisterHotKey(hwnd_, kDisconnectHotkeyId);
                disconnect_hotkey_ = false;
            }
            tray_.remove();
            WTSUnRegisterSessionNotification(hwnd_);
            act_(Action::stop);
            scrub(panel_.view.password);
            PostQuitMessage(0);
            return 0;
        }
        if (taskbar_created_ && msg == taskbar_created_ && !quitting_) {
            last_tray_retry_ = 0;
            tray_.force_reset();
            tray_.add(panel_.view);
            return 0;
        }
        return DefWindowProc(hwnd_, msg, w, l);
    }

    static LRESULT CALLBACK dispatch(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        auto* window = reinterpret_cast<Window*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            window = static_cast<Window*>(reinterpret_cast<CREATESTRUCT*>(l)->lpCreateParams);
            window->hwnd_ = hwnd;
            SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
        }
        return window ? window->message(msg, w, l) : DefWindowProc(hwnd, msg, w, l);
    }

public:
    Window(std::function<View()> poll, std::function<bool(Action)> act, bool start_hidden = false,
           TrustManager trust = {}, FileActions files = {}, ServerManager servers = {})
        : start_hidden_(start_hidden), poll_(std::move(poll)), act_(std::move(act)),
          trust_(std::move(trust)), files_(std::move(files)), servers_(std::move(servers)) {}

    int run(HINSTANCE instance) {
        instance_ = instance;
        HBRUSH bg_brush = CreateSolidBrush(RGB(0x1A, 0x1A, 0x3E));
        WNDCLASS cls{};
        cls.hInstance = instance;
        cls.lpfnWndProc = dispatch;
        cls.lpszClassName = class_name;
        cls.hIcon = LoadIcon(instance, MAKEINTRESOURCE(101));
        cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
        cls.hbrBackground = bg_brush;
        if (!backdrop_.load(instance) || !RegisterClass(&cls)) {
            if (bg_brush) DeleteObject(bg_brush);
            return 1;
        }
        if (!CreateWindow(class_name, L"Sailframe", style, CW_USEDEFAULT, CW_USEDEFAULT,
                          width, height, nullptr, nullptr, instance, this)) {
            UnregisterClass(class_name, instance);
            if (bg_brush) DeleteObject(bg_brush);
            return 1;
        }
        ShowWindow(hwnd_, start_hidden_ ? SW_HIDE : SW_SHOWNORMAL);
        if (start_hidden_) backdrop_.trim_surfaces();
        sync_video_timer();

        MSG msg;
        while (GetMessage(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_KEYDOWN) {
                if (msg.wParam == VK_TAB) {
                    keyboard_focus_ = true;
                    HWND next = GetNextDlgTabItem(hwnd_, GetFocus() == hwnd_ ? nullptr : GetFocus(),
                                                 GetKeyState(VK_SHIFT) < 0);
                    if (next) SetFocus(next);
                    continue;
                }
                if (msg.wParam == VK_RETURN && IsChild(hwnd_, GetFocus())) {
                    if (!(msg.lParam & (1 << 30))) SendMessage(GetFocus(), BM_CLICK, 0, 0);
                    continue;
                }
                if (msg.wParam == VK_ESCAPE && panel_.view.phase == Phase::request) {
                    click(decline);
                    continue;
                }
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        UnregisterClass(class_name, instance);
        if (bg_brush) DeleteObject(bg_brush);
        return 0;
    }
};
} // namespace
} // namespace sailframe::ui

namespace sailframe {
int run_window(HINSTANCE instance, std::function<View()> poll, std::function<bool(Action)> act,
               bool start_hidden, TrustManager trust, FileActions files, ServerManager servers) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput options;
    ULONG_PTR token;
    if (Gdiplus::GdiplusStartup(&token, &options, nullptr) != Gdiplus::Ok) {
        if (SUCCEEDED(com_hr)) CoUninitialize();
        return 1;
    }
    int result = ui::Window(std::move(poll), std::move(act), start_hidden,
                            std::move(trust), std::move(files), std::move(servers)).run(instance);
    Gdiplus::GdiplusShutdown(token);
    if (SUCCEEDED(com_hr)) CoUninitialize();
    return result;
}
} // namespace sailframe
