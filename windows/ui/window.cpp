#include "autostart.h"
#include "backdrop.h"
#include "glass_popups.h"
#include "panel.h"
#include "theme.h"
#include "tray.h"
#include "trust_dialog.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <objbase.h>
#include <windowsx.h>
#include <wtsapi32.h>
#include <algorithm>
#include <cwchar>
#include <memory>
#include <tuple>

namespace sailframe::ui {
using namespace Gdiplus;
namespace {
constexpr wchar_t class_name[] = L"Sailframe.Host";
constexpr DWORD style = WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN;
constexpr int cap_btn_y = 14, cap_btn_s = 32, cap_min_x = width - 84, cap_close_x = width - 46;
constexpr UINT_PTR refresh_timer = 1, feedback_timer = 2, privacy_timer = 3, video_timer = 4;
constexpr Control controls[] = {copy_id, reveal, decline, primary, clear_trust, server_select};

bool changed(const View& a, const View& b) {
    auto snapshot = [](const View& v) {
        return std::tie(v.phase, v.server, v.server_id, v.server_name, v.id, v.password,
                        v.remote, v.route, v.message, v.rtt, v.fps, v.trustable);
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
    bool resume_after_unlock_ = false;
    bool keyboard_focus_ = false;
    bool video_running_ = false;
    bool modal_open_ = false;
    bool moving_ = false;
    bool dragging_ = false;
    bool mouse_tracked_ = false;
    int cap_hover_ = 0;
    int cap_press_ = 0;
    POINT drag_start_screen_{};
    POINT drag_start_win_{};
    ULONGLONG active_since_ = 0;
    std::function<View()> poll_;
    std::function<bool(Action)> act_;
    TrustManager trust_;
    ServerManager servers_;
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
        return {px(cap_min_x - 4), px(cap_btn_y - 4), px(width), px(cap_btn_y + cap_btn_s + 4)};
    }

    int cap_hit(int client_x, int client_y) const {
        const int lx = MulDiv(client_x, 96, dpi_);
        const int ly = MulDiv(client_y, 96, dpi_);
        if (ly >= cap_btn_y && ly < cap_btn_y + cap_btn_s) {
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
                        : (prs ? 0x42ffffff : 0x28ffffff);
                theme::box(g, float(x), float(cap_btn_y), float(cap_btn_s), float(cap_btn_s), 9.f, fill);
            }
            Pen pen(hov || prs ? theme::white : 0xcce4edf5, 1.5f);
            pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            const float cx = float(x) + cap_btn_s / 2.f;
            const float cy = float(cap_btn_y) + cap_btn_s / 2.f;
            if (kind == 1) {
                g.DrawLine(&pen, cx - 5.5f, cy, cx + 5.5f, cy);
            } else {
                theme::draw_close_x(g, cx, cy, 4.8f, hov || prs ? theme::white : 0xcce4edf5, 1.5f);
            }
        };
        draw_btn(1, cap_min_x);
        draw_btn(2, cap_close_x);
    }

    void sync_video_timer() {
        if (!hwnd_) return;
        const bool want = backdrop_.has_video() && IsWindowVisible(hwnd_) && !IsIconic(hwnd_) &&
                          !modal_open_ && !moving_ && !dragging_ && panel_.view.phase != Phase::active;
        if (want && !video_running_) {
            if (SetTimer(hwnd_, video_timer, 40, nullptr)) video_running_ = true;
        } else if (!want && video_running_) {
            KillTimer(hwnd_, video_timer);
            video_running_ = false;
        }
    }

    void show_window() {
        if (!hwnd_) return;
        ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOWNORMAL);
        SetForegroundWindow(hwnd_);
        sync_video_timer();
    }

    void hide_to_tray() {
        if (!hwnd_) return;
        panel_.visible = false;
        KillTimer(hwnd_, privacy_timer);
        redraw();
        ShowWindow(hwnd_, SW_HIDE);
        sync_video_timer();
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
                next.server_id != panel_.view.server_id ||
                next.server_name != panel_.view.server_name ||
                next.server != panel_.view.server;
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
        }
        if (tip_changed) tray_.update_tip(panel_.view);
        redraw(changed_controls);
        if (transition && resume_after_unlock_ &&
            (panel_.view.phase == Phase::idle || panel_.view.phase == Phase::error)) {
            resume_after_unlock_ = false;
            act_(Action::start);
            return;
        }
        if (transition && panel_.view.phase == Phase::request) {
            show_window();
            FLASHWINFO blink{sizeof(blink), hwnd_, FLASHW_TRAY, 4, 0};
            FlashWindowEx(&blink);
        }
    }

    bool confirm_disconnect(const std::wstring& title, const std::wstring& body,
                            const std::wstring& confirm_text) {
        if (panel_.view.phase != Phase::active && panel_.view.phase != Phase::request) return true;
        ModalGuard modal(*this);
        return show_confirm_dialog(hwnd_, instance_, dpi_, title, body, confirm_text);
    }

    void open_server_dialog() {
        if (!servers_.save_custom) return;
        std::optional<CustomServerInput> input;
        {
            ModalGuard modal(*this);
            input = show_server_dialog(hwnd_, instance_, dpi_);
        }
        if (!input) return;
        const std::wstring label = !input->name.empty()
                ? input->name
                : std::wstring(input->host.begin(), input->host.end());
        if (!confirm_disconnect(L"切换服务器",
                L"切换后会断开当前连接，确定切换到「" + label + L"」吗？", L"切换")) {
            return;
        }
        servers_.save_custom(*input);
    }

    void select_server() {
        if (!servers_.list) return;
        const auto items = servers_.list();
        if (items.empty()) {
            open_server_dialog();
            return;
        }
        RECT area{};
        GetWindowRect(GetDlgItem(hwnd_, server_select), &area);
        bool delete_requested = false;
        std::wstring picked;
        {
            ModalGuard modal(*this);
            picked = show_server_menu(hwnd_, instance_, dpi_, area, items,
                                      panel_.view.server_id, &delete_requested);
        }
        if (picked.empty()) return;
        if (picked == L"__add__") {
            open_server_dialog();
            return;
        }
        std::wstring label = picked;
        for (const auto& item : items) {
            if (item.id == picked) {
                label = item.name;
                break;
            }
        }
        if (delete_requested) {
            if (!servers_.remove_custom) return;
            ModalGuard modal(*this);
            const bool active_target = picked == panel_.view.server_id &&
                    (panel_.view.phase == Phase::active || panel_.view.phase == Phase::request);
            const std::wstring body = active_target
                    ? L"将断开当前连接并删除自定义服务器「" + label + L"」，确定继续吗？"
                    : L"确定删除自定义服务器「" + label + L"」吗？";
            if (!show_confirm_dialog(hwnd_, instance_, dpi_, L"删除服务器", body, L"删除")) return;
            servers_.remove_custom(picked);
            return;
        }
        if (picked == panel_.view.server_id || !servers_.select) return;
        if (!confirm_disconnect(L"切换服务器",
                L"切换后会断开当前连接，确定切换到「" + label + L"」吗？", L"切换")) {
            return;
        }
        servers_.select(picked);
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
            resume_after_unlock_ = false;
            act_(Action::reject);
            break;
        case primary:
            switch (panel_.view.phase) {
            case Phase::idle:
                resume_after_unlock_ = false;
                if (panel_.view.server_id.empty()) open_server_dialog();
                else act_(Action::start);
                break;
            case Phase::error:
                resume_after_unlock_ = false;
                act_(Action::start);
                break;
            case Phase::request: act_(Action::accept); break;
            default:
                resume_after_unlock_ = false;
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
            HBRUSH fill = CreateSolidBrush(RGB(0x0A, 0x19, 0x26));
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
            COLORREF border = RGB(0x34, 0x52, 0x6C);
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
            tray_.init(hwnd_, instance_);
            tray_.add(panel_.view);
            return SetTimer(hwnd_, refresh_timer, 130, nullptr) ? 0 : -1;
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
                cap_hover_ = h;
                const RECT cap_rc = caption_rect();
                InvalidateRect(hwnd_, &cap_rc, FALSE);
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
                cap_hover_ = 0;
                const RECT cap_rc = caption_rect();
                InvalidateRect(hwnd_, &cap_rc, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            const int h = cap_hit(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            if (h != 0) {
                cap_press_ = h;
                SetCapture(hwnd_);
                const RECT cap_rc = caption_rect();
                InvalidateRect(hwnd_, &cap_rc, FALSE);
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
                const RECT cap_rc = caption_rect();
                InvalidateRect(hwnd_, &cap_rc, FALSE);
                if (p == h) {
                    if (h == 1) ShowWindow(hwnd_, SW_MINIMIZE);
                    else if (h == 2) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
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
                cap_press_ = 0;
                const RECT cap_rc = caption_rect();
                InvalidateRect(hwnd_, &cap_rc, FALSE);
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
                resume_after_unlock_ = false;
                act_(Action::stop);
                tray_.remove();
            }
            return 0;
        case show_window_message:
            show_window();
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
                update();
            } else if (w == video_timer) {
                if (!IsIconic(hwnd_) && IsWindowVisible(hwnd_) && !modal_open_ && !moving_ && !dragging_ &&
                    panel_.view.phase != Phase::active && backdrop_.advance_frame(dpi_, panel_)) {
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
                    resume_after_unlock_ = false;
                    if (panel_.view.phase == Phase::idle && panel_.view.server_id.empty()) {
                        show_window();
                        open_server_dialog();
                    } else if (panel_.view.phase == Phase::idle || panel_.view.phase == Phase::error) {
                        act_(Action::start);
                    } else if (panel_.view.phase != Phase::stopping) {
                        act_(Action::stop);
                    }
                    break;
                case cmd_autostart: set_autostart(!autostart_enabled()); break;
                case cmd_configure_server:
                    show_window();
                    select_server();
                    break;
                case cmd_exit:
                    quitting_ = true;
                    resume_after_unlock_ = false;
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
                resume_after_unlock_ = panel_.view.phase == Phase::starting ||
                                       panel_.view.phase == Phase::waiting ||
                                       panel_.view.phase == Phase::active;
                act_(Action::stop);
            } else if (w == WTS_CONSOLE_DISCONNECT || w == WTS_REMOTE_DISCONNECT ||
                       w == WTS_SESSION_LOGOFF) {
                resume_after_unlock_ = false;
                act_(Action::stop);
            } else if (w == WTS_SESSION_UNLOCK && resume_after_unlock_) {
                if (panel_.view.phase != Phase::stopping) {
                    resume_after_unlock_ = false;
                    act_(Action::start);
                }
            }
            return 0;
        case WM_POWERBROADCAST:
            if (w == PBT_APMSUSPEND) {
                resume_after_unlock_ = false;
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
            tray_.remove();
            WTSUnRegisterSessionNotification(hwnd_);
            act_(Action::stop);
            scrub(panel_.view.password);
            PostQuitMessage(0);
            return 0;
        }
        if (taskbar_created_ && msg == taskbar_created_) {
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
           TrustManager trust = {}, ServerManager servers = {})
        : start_hidden_(start_hidden), poll_(std::move(poll)), act_(std::move(act)),
          trust_(std::move(trust)), servers_(std::move(servers)) {}

    int run(HINSTANCE instance) {
        instance_ = instance;
        HBRUSH bg_brush = CreateSolidBrush(RGB(0x0A, 0x19, 0x26));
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
        ShowWindow(hwnd_, (start_hidden_ && tray_.added()) ? SW_HIDE : SW_SHOWNORMAL);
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
               bool start_hidden, TrustManager trust, ServerManager servers) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput options;
    ULONG_PTR token;
    if (Gdiplus::GdiplusStartup(&token, &options, nullptr) != Gdiplus::Ok) {
        if (SUCCEEDED(com_hr)) CoUninitialize();
        return 1;
    }
    int result = ui::Window(std::move(poll), std::move(act), start_hidden,
                            std::move(trust), std::move(servers)).run(instance);
    Gdiplus::GdiplusShutdown(token);
    if (SUCCEEDED(com_hr)) CoUninitialize();
    return result;
}
} // namespace sailframe
