#include "trust_dialog.h"
#include "theme.h"
#include <algorithm>
#include <utility>
#include <vector>

namespace sailframe::ui {
using namespace Gdiplus;

namespace {
class TrustDialog {
    static constexpr int dlg_w = 436, dlg_h = 412;
    static constexpr int list_x = 24, list_y = 110, list_w = dlg_w - 48, list_h = 192;
    static constexpr int row_h = 52, row_gap = 8, row_stride = row_h + row_gap;
    enum HitKind { hit_none = 0, hit_close, hit_select_all, hit_row, hit_cancel, hit_delete };

    HWND owner_{};
    HWND hwnd_{};
    UINT dpi_ = 96;
    std::wstring server_;
    TrustManager trust_;
    std::vector<TrustedItem> items_;
    std::vector<bool> checked_;
    int scroll_y_ = 0;
    int hit_kind_ = hit_none, hit_index_ = -1;
    int press_kind_ = hit_none, press_index_ = -1;
    bool closed_ = false;
    bool any_removed_ = false;
    int status_kind_ = 0;
    std::wstring status_text_;

    int px(int n) const { return MulDiv(n, dpi_, 96); }
    int dp_inv(int p) const { return MulDiv(p, 96, dpi_); }

    int max_scroll() const {
        const int total = items_.empty() ? 0 : int(items_.size()) * row_stride - row_gap;
        return std::max(0, total - list_h);
    }

    int picked_count() const {
        int count = 0;
        for (bool c : checked_) if (c) ++count;
        return count;
    }

    void reload() {
        items_ = trust_.list ? trust_.list() : std::vector<TrustedItem>{};
        checked_.assign(items_.size(), false);
        scroll_y_ = std::clamp(scroll_y_, 0, max_scroll());
    }

    std::pair<int, int> hit_test(POINT client_pt) const {
        const int x = dp_inv(client_pt.x), y = dp_inv(client_pt.y);
        if (x >= dlg_w - 48 && x <= dlg_w - 14 && y >= 14 && y <= 48)
            return {hit_close, -1};
        if (y >= dlg_h - 68 && y <= dlg_h - 24) {
            if (items_.empty()) {
                if (x >= dlg_w - 134 && x <= dlg_w - 24) return {hit_cancel, -1};
            } else {
                if (x >= 24 && x <= 140) return {hit_cancel, -1};
                if (x >= dlg_w - 178 && x <= dlg_w - 24) return {hit_delete, -1};
            }
        }
        if (!items_.empty()) {
            if (x >= 24 && x <= 140 && y >= 66 && y <= 98) return {hit_select_all, -1};
            if (x >= list_x && x <= list_x + list_w && y >= list_y && y < list_y + list_h) {
                const int rel = y - list_y + scroll_y_;
                const int idx = rel / row_stride;
                const int in_row = rel % row_stride;
                if (idx >= 0 && idx < int(items_.size()) && in_row < row_h)
                    return {hit_row, idx};
            }
        }
        return {hit_none, -1};
    }

    void draw_checkbox(Graphics& g, float x, float y, int state) const {
        GraphicsPath p;
        theme::add_rounded(p, x, y, 18.f, 18.f, 5.f);
        if (state > 0) {
            SolidBrush fill(theme::accent);
            g.FillPath(&fill, &p);
            Pen check(theme::night, 2.0f);
            check.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            check.SetLineJoin(LineJoinRound);
            if (state == 1) {
                PointF pts[] = {{x + 4.2f, y + 9.2f}, {x + 7.6f, y + 12.8f}, {x + 13.8f, y + 5.6f}};
                g.DrawLines(&check, pts, 3);
            } else {
                g.DrawLine(&check, x + 4.8f, y + 9.f, x + 13.2f, y + 9.f);
            }
        } else {
            SolidBrush fill(0x661a1a3e);
            g.FillPath(&fill, &p);
            Pen rim(0x5ac38d94, 1.2f);
            g.DrawPath(&rim, &p);
        }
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
            theme::add_rounded(rim_path, 0.7f, 0.7f, float(dlg_w) - 1.4f, float(dlg_h) - 1.4f, 21.f);
            Pen rim(theme::popup_rim, 1.2f);
            g.DrawPath(&rim, &rim_path);

            theme::label(g, L"清除可信设备", 24.f, 18.f, 128.f, 32.f, 19.f, theme::white, true,
                         StringAlignmentNear, L"Microsoft YaHei UI", false);
            if (!server_.empty()) {
                theme::box(g, 152.f, 23.f, 50.f, 22.f, 11.f, 0x721a1a3e);
                theme::box(g, 152.f, 23.f, 50.f, 22.f, 11.f, 0x48d4a574, 1.0f);
                theme::label(g, server_, 152.f, 23.f, 50.f, 22.f, 11.5f, theme::muted, true,
                             StringAlignmentCenter, L"Microsoft YaHei UI", false);
            }

            {
                const bool hov = hit_kind_ == hit_close;
                const bool prs = press_kind_ == hit_close;
                if (hov || prs) {
                    theme::box(g, float(dlg_w - 48), 16.f, 32.f, 32.f, 9.f,
                               prs ? 0x45ffffff : 0x24ffffff);
                }
                theme::draw_close_x(g, float(dlg_w - 32), 32.f, 5.f,
                                    hov ? theme::white : theme::muted, 1.7f);
            }

            const int total = int(items_.size());
            const int picked = picked_count();
            if (total > 0) {
                const int all_state = picked == total ? 1 : (picked > 0 ? 2 : 0);
                draw_checkbox(g, 24.f, 72.f, all_state);
                theme::label(g, L"全选", 50.f, 68.f, 80.f, 26.f, 13.5f,
                             hit_kind_ == hit_select_all ? theme::white : theme::label_mist, true,
                             StringAlignmentNear, L"Microsoft YaHei UI", false);
                theme::label(g, L"已选 " + std::to_wstring(picked) + L" / " + std::to_wstring(total),
                             220.f, 68.f, float(dlg_w - 244), 26.f, 12.f, theme::muted, false,
                             StringAlignmentFar, L"Microsoft YaHei UI", false);
                Pen div(0x38cfc4dc, 1.0f);
                g.DrawLine(&div, 24.f, 102.f, float(dlg_w - 24), 102.f);

                auto st = g.Save();
                g.SetClip(RectF{float(list_x), float(list_y), float(list_w), float(list_h)});
                const int ms = max_scroll();
                const float rw = float(list_w - (ms > 0 ? 8 : 0));
                for (int i = 0; i < total; ++i) {
                    const float ry = float(list_y + i * row_stride - scroll_y_);
                    if (ry + row_h < list_y || ry > list_y + list_h) continue;
                    const bool chk = checked_[i];
                    const bool hov = hit_kind_ == hit_row && hit_index_ == i;
                    const bool prs = press_kind_ == hit_row && press_index_ == i;
                    const ARGB fill = prs ? 0x38c38d94 : chk ? 0x24c38d94 : hov ? 0x1ac38d94 : 0x781a1a3e;
                    theme::box(g, float(list_x), ry, rw, float(row_h), 14.f, fill);
                    theme::box(g, float(list_x), ry, rw, float(row_h), 14.f,
                               chk ? 0x90d4a574 : (hov ? 0x60d4a574 : 0x3dc38d94), 1.0f);
                    draw_checkbox(g, float(list_x + 14), ry + 17.f, chk ? 1 : 0);
                    theme::label(g, items_[i].title, float(list_x + 44), ry + 7.f, float(list_w - 64), 20.f,
                                 13.5f, theme::paper, true, StringAlignmentNear, L"Microsoft YaHei UI", false);
                    theme::label(g, items_[i].detail, float(list_x + 44), ry + 27.f, float(list_w - 64), 18.f,
                                 11.5f, theme::muted, false, StringAlignmentNear, L"Microsoft YaHei UI", false);
                }
                g.Restore(st);

                if (ms > 0) {
                    const float total_h = float(total * row_stride - row_gap);
                    const float thumb_h = std::max(28.f, float(list_h) * float(list_h) / total_h);
                    const float thumb_y = float(list_y) + (float(list_h) - thumb_h) * (float(scroll_y_) / float(ms));
                    theme::box(g, float(list_x + list_w - 4), thumb_y, 3.5f, thumb_h, 1.7f, 0x55d4a574);
                }
            } else {
                theme::label(g, L"当前服务器没有可信设备", 24.f, 156.f, float(dlg_w - 48), 30.f,
                             14.5f, theme::muted, false, StringAlignmentCenter, L"Microsoft YaHei UI", false);
            }

            if (status_kind_ != 0 && !status_text_.empty()) {
                theme::label(g, status_text_, 24.f, float(dlg_h - 102), float(dlg_w - 48), 24.f,
                             12.5f, status_kind_ > 0 ? theme::accent : theme::coral, true,
                             StringAlignmentNear, L"Microsoft YaHei UI", false);
            }

            Pen foot_div(0x38cfc4dc, 1.0f);
            g.DrawLine(&foot_div, 24.f, float(dlg_h - 76), float(dlg_w - 24), float(dlg_h - 76));

            if (items_.empty()) {
                const bool hov = hit_kind_ == hit_cancel;
                const bool prs = press_kind_ == hit_cancel;
                theme::box(g, float(dlg_w - 134), float(dlg_h - 62), 110.f, 40.f, 20.f,
                           prs ? 0x38c38d94 : hov ? 0x28c38d94 : 0x1e645879);
                theme::box(g, float(dlg_w - 134), float(dlg_h - 62), 110.f, 40.f, 20.f, 0x55d4a574, 1.0f);
                theme::label(g, L"关闭", float(dlg_w - 134), float(dlg_h - 62), 110.f, 40.f,
                             14.f, theme::paper, true, StringAlignmentCenter, L"Microsoft YaHei UI", false);
            } else {
                {
                    const bool hov = hit_kind_ == hit_cancel;
                    const bool prs = press_kind_ == hit_cancel;
                    theme::box(g, 24.f, float(dlg_h - 62), 112.f, 40.f, 20.f,
                               prs ? 0x38c38d94 : hov ? 0x28c38d94 : 0x1e645879);
                    theme::box(g, 24.f, float(dlg_h - 62), 112.f, 40.f, 20.f, 0x55d4a574, 1.0f);
                    theme::label(g, L"取消", 24.f, float(dlg_h - 62), 112.f, 40.f,
                                 14.f, theme::paper, true, StringAlignmentCenter, L"Microsoft YaHei UI", false);
                }
                {
                    const bool enabled = picked > 0;
                    const bool hov = enabled && hit_kind_ == hit_delete;
                    const bool prs = enabled && press_kind_ == hit_delete;
                    const ARGB fill = !enabled ? 0x2c603848
                                    : prs ? theme::danger_press
                                    : hov ? theme::danger_hover : theme::danger_fill;
                    theme::box(g, float(dlg_w - 178), float(dlg_h - 62), 154.f, 40.f, 20.f, fill);
                    theme::box(g, float(dlg_w - 178), float(dlg_h - 62), 154.f, 40.f, 20.f,
                               enabled ? theme::danger_rim : 0x38c38d94, 1.0f);
                    std::wstring del_label = picked > 0
                            ? L"清除所选 (" + std::to_wstring(picked) + L")"
                            : L"清除所选";
                    theme::label(g, del_label, float(dlg_w - 178), float(dlg_h - 62), 154.f, 40.f,
                                 14.f, enabled ? 0xfff4ced5 : 0x68f4ced5, true,
                                 StringAlignmentCenter, L"Microsoft YaHei UI", false);
                }
            }
        }
        Graphics(dc).DrawImage(&bmp, 0, 0, pw, ph);
    }

    void trigger_hit(int kind, int index) {
        if (kind == hit_close || kind == hit_cancel) {
            closed_ = true;
            DestroyWindow(hwnd_);
        } else if (kind == hit_select_all && !items_.empty()) {
            const bool next = picked_count() != int(items_.size());
            std::fill(checked_.begin(), checked_.end(), next);
            status_kind_ = 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
        } else if (kind == hit_row && index >= 0 && index < int(items_.size())) {
            checked_[index] = !checked_[index];
            status_kind_ = 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
        } else if (kind == hit_delete) {
            std::vector<std::pair<std::string, std::string>> targets;
            for (size_t i = 0; i < items_.size(); ++i) {
                if (checked_[i]) targets.emplace_back(items_[i].host, items_[i].key);
            }
            if (targets.empty() || !trust_.remove) return;
            const int removed = trust_.remove(targets);
            if (removed > 0) {
                any_removed_ = true;
                reload();
                status_kind_ = 1;
                status_text_ = L"已清除 " + std::to_wstring(removed) + L" 台可信设备";
            } else {
                status_kind_ = -1;
                status_text_ = L"清除失败，请重试";
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }

    LRESULT message(UINT msg, WPARAM w, LPARAM l) {
        switch (msg) {
        case WM_SETCURSOR:
            SetCursor(LoadCursor(nullptr, hit_kind_ != hit_none ? IDC_HAND : IDC_ARROW));
            return TRUE;
        case WM_MOUSEMOVE: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            auto [k, idx] = hit_test(pt);
            if (k != hit_kind_ || idx != hit_index_) {
                hit_kind_ = k;
                hit_index_ = idx;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            hit_kind_ = hit_none;
            hit_index_ = -1;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            auto [k, idx] = hit_test(pt);
            press_kind_ = k;
            press_index_ = idx;
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            const int pk = press_kind_, pi = press_index_;
            press_kind_ = hit_none;
            press_index_ = -1;
            if (GetCapture() == hwnd_) ReleaseCapture();
            auto [k, idx] = hit_test(pt);
            InvalidateRect(hwnd_, nullptr, FALSE);
            if (pk != hit_none && k == pk && idx == pi) trigger_hit(k, idx);
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (press_kind_ != hit_none) {
                press_kind_ = hit_none;
                press_index_ = -1;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL: {
            const int ms = max_scroll();
            if (ms > 0) {
                const int delta = GET_WHEEL_DELTA_WPARAM(w);
                const int next = std::clamp(scroll_y_ - delta / 3, 0, ms);
                if (next != scroll_y_) {
                    scroll_y_ = next;
                    POINT pt{};
                    GetCursorPos(&pt);
                    ScreenToClient(hwnd_, &pt);
                    auto [k, idx] = hit_test(pt);
                    hit_kind_ = k;
                    hit_index_ = idx;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (w == VK_ESCAPE) {
                closed_ = true;
                DestroyWindow(hwnd_);
                return 0;
            }
            if ((w == 'A' || w == 'a') && (GetKeyState(VK_CONTROL) < 0) && !items_.empty()) {
                trigger_hit(hit_select_all, -1);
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
        auto* self = reinterpret_cast<TrustDialog*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<TrustDialog*>(reinterpret_cast<CREATESTRUCT*>(l)->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return self ? self->message(msg, w, l) : DefWindowProc(hwnd, msg, w, l);
    }

public:
    TrustDialog(HWND owner, UINT dpi, std::wstring server, TrustManager trust)
        : owner_(owner), dpi_(dpi), server_(std::move(server)), trust_(std::move(trust)) {}

    bool show_modal(HINSTANCE instance) {
        reload();
        constexpr wchar_t cls_name[] = L"Sailframe.TrustDialog";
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
        hwnd_ = CreateWindowExW(0, cls_name, L"清除可信设备", WS_POPUP | WS_CLIPCHILDREN,
                                x, y, pw, ph, owner_, nullptr, instance, this);
        if (!hwnd_) return false;
        theme::apply_rounded_region(hwnd_, pw, ph, px(44));
        EnableWindow(owner_, FALSE);
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        SetFocus(hwnd_);
        theme::run_modal_loop(closed_);
        EnableWindow(owner_, TRUE);
        SetForegroundWindow(owner_);
        return any_removed_;
    }
};
} // namespace

bool show_trust_dialog(HWND owner, HINSTANCE instance, UINT dpi,
                       std::wstring server, TrustManager trust) {
    TrustDialog dialog(owner, dpi, std::move(server), std::move(trust));
    return dialog.show_modal(instance);
}
} // namespace sailframe::ui
