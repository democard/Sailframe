#include "glass_popups.h"
#include "theme.h"
#include <algorithm>
#include <array>

namespace sailframe::ui {
using namespace Gdiplus;

namespace {
class ServerMenu {
    struct Option {
        const wchar_t* id;
        const wchar_t* name;
    };
    static constexpr std::array<Option, 2> options = {{
        {L"primary", L"主服务器"},
        {L"secondary", L"备用服务器"},
    }};
    static constexpr int pad = 8, row_h = 42, row_gap = 4;

    HWND owner_{};
    HWND hwnd_{};
    UINT dpi_ = 96;
    int menu_w_ = 328;
    int menu_h_ = pad * 2 + row_h * 2 + row_gap;
    std::wstring current_id_;
    std::wstring chosen_;
    int hover_ = -1;
    int press_ = -1;
    bool closed_ = false;

    int px(int n) const { return MulDiv(n, dpi_, 96); }
    int dp_inv(int p) const { return MulDiv(p, 96, dpi_); }

    int hit_row(POINT client_pt) const {
        const int x = dp_inv(client_pt.x), y = dp_inv(client_pt.y);
        if (x < pad || x > menu_w_ - pad) return -1;
        for (int i = 0; i < int(options.size()); ++i) {
            const int ry = pad + i * (row_h + row_gap);
            if (y >= ry && y < ry + row_h) return i;
        }
        return -1;
    }

    void paint(HDC dc) const {
        const int pw = px(menu_w_), ph = px(menu_h_);
        Bitmap bmp(pw, ph, PixelFormat32bppRGB);
        {
            Graphics g(&bmp);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            g.ScaleTransform(dpi_ / 96.f, dpi_ / 96.f);

            LinearGradientBrush bg(PointF{0.f, 0.f}, PointF{0.f, float(menu_h_)},
                                   Color(theme::popup_top), Color(theme::popup_bot));
            g.FillRectangle(&bg, 0, 0, menu_w_, menu_h_);

            GraphicsPath rim_path;
            theme::add_rounded(rim_path, 0.7f, 0.7f, float(menu_w_) - 1.4f, float(menu_h_) - 1.4f, 13.f);
            Pen rim(theme::popup_rim, 1.1f);
            g.DrawPath(&rim, &rim_path);

            for (int i = 0; i < int(options.size()); ++i) {
                const bool active = current_id_ == options[i].id;
                const bool hov = hover_ == i;
                const bool prs = press_ == i;
                const float ry = float(pad + i * (row_h + row_gap));
                const float rw = float(menu_w_ - pad * 2);
                if (prs || hov || active) {
                    const ARGB fill = prs ? 0x24ffffff : hov ? 0x16ffffff : 0x1effffff;
                    theme::box(g, float(pad), ry, rw, float(row_h), 10.f, fill);
                    if (active) theme::box(g, float(pad), ry, rw, float(row_h), 10.f, 0x36ffffff, 1.0f);
                }
                theme::label(g, options[i].name, float(pad + 14), ry, rw - 52.f, float(row_h),
                             14.f, theme::white, active || hov, StringAlignmentNear,
                             L"Microsoft YaHei UI", false);
                if (active) {
                    Pen ck(theme::accent, 2.0f);
                    ck.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                    ck.SetLineJoin(LineJoinRound);
                    const float cx = float(menu_w_ - pad - 24), cy = ry + float(row_h) / 2.f;
                    PointF pts[] = {{cx - 5.f, cy}, {cx - 1.f, cy + 4.f}, {cx + 6.f, cy - 4.f}};
                    g.DrawLines(&ck, pts, 3);
                }
            }
        }
        Graphics(dc).DrawImage(&bmp, 0, 0, pw, ph);
    }

    LRESULT message(UINT msg, WPARAM w, LPARAM l) {
        switch (msg) {
        case WM_SETCURSOR:
            SetCursor(LoadCursor(nullptr, hover_ >= 0 ? IDC_HAND : IDC_ARROW));
            return TRUE;
        case WM_MOUSEMOVE: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            const int h = hit_row(pt);
            if (h != hover_) {
                hover_ = h;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            hover_ = -1;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            press_ = hit_row(pt);
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            const int p = press_;
            press_ = -1;
            if (GetCapture() == hwnd_) ReleaseCapture();
            const int h = hit_row(pt);
            InvalidateRect(hwnd_, nullptr, FALSE);
            if (p >= 0 && p == h) {
                chosen_ = options[p].id;
                closed_ = true;
                DestroyWindow(hwnd_);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (press_ != -1) {
                press_ = -1;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case WM_KEYDOWN:
            if (w == VK_ESCAPE) {
                closed_ = true;
                DestroyWindow(hwnd_);
                return 0;
            }
            if (w == VK_UP || w == VK_DOWN) {
                if (hover_ < 0) hover_ = current_id_ == L"secondary" ? 1 : 0;
                else hover_ = (hover_ + (w == VK_DOWN ? 1 : int(options.size()) - 1)) % int(options.size());
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (w == VK_RETURN && hover_ >= 0) {
                chosen_ = options[hover_].id;
                closed_ = true;
                DestroyWindow(hwnd_);
                return 0;
            }
            break;
        case WM_ACTIVATE:
            if (LOWORD(w) == WA_INACTIVE && !closed_) {
                closed_ = true;
                DestroyWindow(hwnd_);
                return 0;
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd_, &ps);
            paint(dc);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_CLOSE:
            closed_ = true;
            DestroyWindow(hwnd_);
            return 0;
        case WM_NCDESTROY:
            closed_ = true;
            return 0;
        }
        return DefWindowProc(hwnd_, msg, w, l);
    }

    static LRESULT CALLBACK dispatch(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<ServerMenu*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<ServerMenu*>(reinterpret_cast<CREATESTRUCT*>(l)->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return self ? self->message(msg, w, l) : DefWindowProc(hwnd, msg, w, l);
    }

public:
    ServerMenu(HWND owner, UINT dpi, std::wstring current_id)
        : owner_(owner), dpi_(dpi), current_id_(std::move(current_id)) {}

    std::wstring show(HINSTANCE instance, const RECT& anchor) {
        constexpr wchar_t cls_name[] = L"Sailframe.ServerMenu";
        static bool registered = false;
        if (!registered) {
            WNDCLASSW wc{};
            wc.hInstance = instance;
            wc.lpfnWndProc = dispatch;
            wc.lpszClassName = cls_name;
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            if (!RegisterClassW(&wc)) return {};
            registered = true;
        }
        menu_w_ = std::max(240, dp_inv(anchor.right - anchor.left));
        const int pw = px(menu_w_), ph = px(menu_h_);
        const int gap = px(6);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfo(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &mi);
        const int x = anchor.left;
        int y = anchor.bottom + gap;
        if (y + ph > mi.rcWork.bottom) y = anchor.top - gap - ph;

        hwnd_ = CreateWindowExW(WS_EX_TOPMOST, cls_name, L"", WS_POPUP | WS_CLIPCHILDREN,
                                x, y, pw, ph, owner_, nullptr, instance, this);
        if (!hwnd_) return {};
        theme::apply_rounded_region(hwnd_, pw, ph, px(28));
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        SetFocus(hwnd_);
        theme::run_modal_loop(closed_);
        return chosen_;
    }
};

class ConfirmDialog {
    static constexpr int dlg_w = 388, dlg_h = 204;
    enum HitKind { hit_none = 0, hit_close, hit_cancel, hit_confirm };

    HWND owner_{};
    HWND hwnd_{};
    UINT dpi_ = 96;
    std::wstring title_, body_, confirm_text_;
    int hit_ = hit_none, press_ = hit_none;
    bool closed_ = false;
    bool confirmed_ = false;

    int px(int n) const { return MulDiv(n, dpi_, 96); }
    int dp_inv(int p) const { return MulDiv(p, 96, dpi_); }

    int hit_test(POINT client_pt) const {
        const int x = dp_inv(client_pt.x), y = dp_inv(client_pt.y);
        if (x >= dlg_w - 48 && x <= dlg_w - 14 && y >= 14 && y <= 48) return hit_close;
        if (y >= dlg_h - 62 && y <= dlg_h - 22) {
            if (x >= 24 && x <= 144) return hit_cancel;
            if (x >= dlg_w - 156 && x <= dlg_w - 24) return hit_confirm;
        }
        return hit_none;
    }

    void paint(HDC dc) const {
        const int pw = px(dlg_w), ph = px(dlg_h);
        Bitmap bmp(pw, ph, PixelFormat32bppRGB);
        {
            Graphics g(&bmp);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            g.ScaleTransform(dpi_ / 96.f, dpi_ / 96.f);

            LinearGradientBrush bg(PointF{0.f, 0.f}, PointF{0.f, float(dlg_h)},
                                   Color(theme::popup_top), Color(theme::popup_bot));
            g.FillRectangle(&bg, 0, 0, dlg_w, dlg_h);

            GraphicsPath rim_path;
            theme::add_rounded(rim_path, 0.7f, 0.7f, float(dlg_w) - 1.4f, float(dlg_h) - 1.4f, 19.f);
            Pen rim(theme::popup_rim, 1.2f);
            g.DrawPath(&rim, &rim_path);

            theme::label(g, title_, 24.f, 18.f, float(dlg_w - 76), 30.f, 18.f,
                         theme::white, true, StringAlignmentNear, L"Microsoft YaHei UI", false);

            {
                const bool hov = hit_ == hit_close;
                const bool prs = press_ == hit_close;
                if (hov || prs) {
                    theme::box(g, float(dlg_w - 48), 16.f, 32.f, 32.f, 9.f,
                               prs ? 0x45ffffff : 0x24ffffff);
                }
                theme::draw_close_x(g, float(dlg_w - 32), 32.f, 5.f,
                                    hov ? theme::white : theme::muted, 1.7f);
            }

            {
                Font font(L"Microsoft YaHei UI", 13.5f, FontStyleRegular, UnitPixel);
                StringFormat fmt;
                fmt.SetLineAlignment(StringAlignmentCenter);
                SolidBrush brush(theme::muted);
                g.DrawString(body_.c_str(), int(body_.size()), &font,
                             RectF{24.f, 56.f, float(dlg_w - 48), 62.f}, &fmt, &brush);
            }

            Pen foot_div(0x24e1fff1, 1.0f);
            g.DrawLine(&foot_div, 24.f, float(dlg_h - 76), float(dlg_w - 24), float(dlg_h - 76));

            {
                const bool hov = hit_ == hit_cancel;
                const bool prs = press_ == hit_cancel;
                theme::box(g, 24.f, float(dlg_h - 62), 120.f, 40.f, 11.f,
                           prs ? 0x52e2fff3 : hov ? 0x3ce2fff3 : 0x26e2fff3);
                theme::box(g, 24.f, float(dlg_h - 62), 120.f, 40.f, 11.f, 0x58e3fff4, 1.0f);
                theme::label(g, L"取消", 24.f, float(dlg_h - 62), 120.f, 40.f,
                             14.f, theme::white, true, StringAlignmentCenter, L"Microsoft YaHei UI", false);
            }
            {
                const bool hov = hit_ == hit_confirm;
                const bool prs = press_ == hit_confirm;
                const ARGB fill = prs ? theme::danger_press : hov ? theme::danger_hover : theme::danger_fill;
                theme::box(g, float(dlg_w - 156), float(dlg_h - 62), 132.f, 40.f, 11.f, fill);
                theme::box(g, float(dlg_w - 156), float(dlg_h - 62), 132.f, 40.f, 11.f,
                           theme::danger_rim, 1.0f);
                theme::label(g, confirm_text_, float(dlg_w - 156), float(dlg_h - 62), 132.f, 40.f,
                             14.f, theme::white, true, StringAlignmentCenter, L"Microsoft YaHei UI", false);
            }
        }
        Graphics(dc).DrawImage(&bmp, 0, 0, pw, ph);
    }

    LRESULT message(UINT msg, WPARAM w, LPARAM l) {
        switch (msg) {
        case WM_SETCURSOR:
            SetCursor(LoadCursor(nullptr, hit_ != hit_none ? IDC_HAND : IDC_ARROW));
            return TRUE;
        case WM_MOUSEMOVE: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            const int h = hit_test(pt);
            if (h != hit_) {
                hit_ = h;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            hit_ = hit_none;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            press_ = hit_test(pt);
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            const int p = press_;
            press_ = hit_none;
            if (GetCapture() == hwnd_) ReleaseCapture();
            const int h = hit_test(pt);
            InvalidateRect(hwnd_, nullptr, FALSE);
            if (p != hit_none && p == h) {
                if (h == hit_confirm) confirmed_ = true;
                closed_ = true;
                DestroyWindow(hwnd_);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (press_ != hit_none) {
                press_ = hit_none;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case WM_KEYDOWN:
            if (w == VK_ESCAPE) {
                closed_ = true;
                DestroyWindow(hwnd_);
                return 0;
            }
            if (w == VK_RETURN) {
                confirmed_ = true;
                closed_ = true;
                DestroyWindow(hwnd_);
                return 0;
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd_, &ps);
            paint(dc);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_CLOSE:
            closed_ = true;
            DestroyWindow(hwnd_);
            return 0;
        case WM_NCDESTROY:
            closed_ = true;
            return 0;
        }
        return DefWindowProc(hwnd_, msg, w, l);
    }

    static LRESULT CALLBACK dispatch(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<ConfirmDialog*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<ConfirmDialog*>(reinterpret_cast<CREATESTRUCT*>(l)->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return self ? self->message(msg, w, l) : DefWindowProc(hwnd, msg, w, l);
    }

public:
    ConfirmDialog(HWND owner, UINT dpi, std::wstring title, std::wstring body, std::wstring confirm_text)
        : owner_(owner), dpi_(dpi), title_(std::move(title)),
          body_(std::move(body)), confirm_text_(std::move(confirm_text)) {}

    bool show_modal(HINSTANCE instance) {
        constexpr wchar_t cls_name[] = L"Sailframe.ConfirmDialog";
        static bool registered = false;
        if (!registered) {
            WNDCLASSW wc{};
            wc.hInstance = instance;
            wc.lpfnWndProc = dispatch;
            wc.lpszClassName = cls_name;
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            if (!RegisterClassW(&wc)) return false;
            registered = true;
        }
        RECT rc{};
        GetWindowRect(owner_, &rc);
        const int pw = px(dlg_w), ph = px(dlg_h);
        const int x = rc.left + (rc.right - rc.left - pw) / 2;
        const int y = rc.top + (rc.bottom - rc.top - ph) / 2;
        hwnd_ = CreateWindowExW(0, cls_name, title_.c_str(), WS_POPUP | WS_CLIPCHILDREN,
                                x, y, pw, ph, owner_, nullptr, instance, this);
        if (!hwnd_) return false;
        theme::apply_rounded_region(hwnd_, pw, ph, px(40));
        EnableWindow(owner_, FALSE);
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        SetFocus(hwnd_);
        theme::run_modal_loop(closed_);
        EnableWindow(owner_, TRUE);
        SetForegroundWindow(owner_);
        return confirmed_;
    }
};
} // namespace

std::wstring show_server_menu(HWND owner, HINSTANCE instance, UINT dpi,
                              const RECT& anchor, const std::wstring& current_id) {
    ServerMenu menu(owner, dpi, current_id);
    return menu.show(instance, anchor);
}

bool show_confirm_dialog(HWND owner, HINSTANCE instance, UINT dpi,
                         const std::wstring& title, const std::wstring& body,
                         const std::wstring& confirm_text) {
    ConfirmDialog dlg(owner, dpi, title, body, confirm_text);
    return dlg.show_modal(instance);
}
} // namespace sailframe::ui
