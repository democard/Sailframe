#include "glass_popups.h"
#include "theme.h"
#include "tray.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>

namespace sailframe::ui {
using namespace Gdiplus;

namespace {
std::string trim_ascii(std::string_view value) {
    std::size_t start = 0;
    while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) ++start;
    std::size_t end = value.size();
    while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1]))) --end;
    return std::string(value.substr(start, end - start));
}

std::wstring trim_wide(std::wstring_view value) {
    std::size_t start = 0;
    while (start < value.size() && (value[start] == L' ' || value[start] == L'\t' ||
                                    value[start] == L'\r' || value[start] == L'\n'))
        ++start;
    std::size_t end = value.size();
    while (end > start && (value[end - 1] == L' ' || value[end - 1] == L'\t' ||
                           value[end - 1] == L'\r' || value[end - 1] == L'\n'))
        --end;
    return std::wstring(value.substr(start, end - start));
}

std::string wide_to_utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()),
                                          nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return {};
    std::string out(bytes, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), bytes, nullptr, nullptr);
    return out;
}

bool valid_host(std::string_view host) {
    if (host.empty() || host.size() > 253) return false;
    auto is_alnum = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    };
    if (!is_alnum(host.front()) || !is_alnum(host.back())) return false;
    bool prev_dot = false;
    for (char c : host) {
        if (!is_alnum(c) && c != '.' && c != '-') return false;
        if (c == '.' && prev_dot) return false;
        prev_dot = (c == '.');
    }
    return true;
}

bool valid_pin(std::string_view pin) {
    if (pin.size() != 44 || pin[43] != '=') return false;
    constexpr std::string_view alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (std::size_t i = 0; i < 43; ++i)
        if (alphabet.find(pin[i]) == std::string_view::npos) return false;
    return std::string_view("AEIMQUYcgkosw048").find(pin[42]) != std::string_view::npos;
}

std::wstring read_edit_text(HWND edit) {
    const int len = GetWindowTextLengthW(edit);
    if (len <= 0) return {};
    std::wstring text(len + 1, L'\0');
    GetWindowTextW(edit, text.data(), len + 1);
    text.resize(len);
    return text;
}

class ServerMenu {
    static constexpr int pad = 8, row_h = 50, row_gap = 4, add_h = 42, del_size = 24;

    HWND owner_{};
    HWND hwnd_{};
    UINT dpi_ = 96;
    std::vector<ServerItem> items_;
    std::wstring current_id_;
    std::wstring chosen_;
    bool delete_requested_ = false;
    int menu_w_ = 328;
    int menu_h_ = 100;
    int hover_ = -1;
    bool hover_del_ = false;
    int press_ = -1;
    bool press_del_ = false;
    bool closed_ = false;

    int px(int n) const { return MulDiv(n, dpi_, 96); }
    int dp_inv(int p) const { return MulDiv(p, 96, dpi_); }
    int add_index() const { return int(items_.size()); }

    RECT row_rect_dp(int index) const {
        if (index == add_index()) {
            const int items_h = items_.empty() ? 0 : int(items_.size()) * row_h + (int(items_.size()) - 1) * row_gap;
            const int y = pad + items_h + (items_.empty() ? 0 : 10);
            return {pad, y, menu_w_ - pad, y + add_h};
        }
        const int y = pad + index * (row_h + row_gap);
        return {pad, y, menu_w_ - pad, y + row_h};
    }

    RECT del_rect_dp(int index) const {
        const RECT r = row_rect_dp(index);
        const int cx = r.right - 20;
        const int cy = (r.top + r.bottom) / 2;
        return {cx - del_size / 2, cy - del_size / 2, cx + del_size / 2, cy + del_size / 2};
    }

    void hit_test(POINT client_pt, int& out_row, bool& out_del) const {
        out_row = -1;
        out_del = false;
        const int x = dp_inv(client_pt.x), y = dp_inv(client_pt.y);
        for (int i = 0; i <= add_index(); ++i) {
            const RECT r = row_rect_dp(i);
            if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) {
                out_row = i;
                if (i < add_index() && items_[i].custom) {
                    const RECT dr = del_rect_dp(i);
                    out_del = x >= dr.left && x < dr.right && y >= dr.top && y < dr.bottom;
                }
                return;
            }
        }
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

            for (int i = 0; i < int(items_.size()); ++i) {
                const auto& item = items_[i];
                const bool active = current_id_ == item.id;
                const bool hov = hover_ == i && !hover_del_;
                const bool prs = press_ == i && !press_del_;
                const RECT r = row_rect_dp(i);
                const float rw = float(r.right - r.left);
                const float rh = float(r.bottom - r.top);
                if (prs || hov || active) {
                    const ARGB fill = prs ? 0x3cc38d94 : hov ? 0x2ac38d94 : 0x26d4a574;
                    theme::box(g, float(r.left), float(r.top), rw, rh, 10.f, fill);
                    if (active) theme::box(g, float(r.left), float(r.top), rw, rh, 10.f, 0x55d4a574, 1.0f);
                }
                const float text_w = item.custom ? rw - 72.f : rw - 48.f;
                theme::label(g, item.name, float(r.left + 12), float(r.top + 5), text_w, 22.f,
                             13.5f, theme::white, active || hov, StringAlignmentNear,
                             L"Microsoft YaHei UI", false);
                theme::label(g, item.endpoint, float(r.left + 12), float(r.top + 26), text_w, 18.f,
                             11.5f, theme::muted, false, StringAlignmentNear,
                             L"Segoe UI", false);
                if (active) {
                    Pen ck(theme::accent, 2.0f);
                    ck.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                    ck.SetLineJoin(LineJoinRound);
                    const float cx = item.custom ? float(r.right - 46) : float(r.right - 22);
                    const float cy = float(r.top) + rh / 2.f;
                    PointF pts[] = {{cx - 5.f, cy}, {cx - 1.f, cy + 4.f}, {cx + 6.f, cy - 4.f}};
                    g.DrawLines(&ck, pts, 3);
                }
                if (item.custom) {
                    const RECT dr = del_rect_dp(i);
                    const bool d_hov = hover_ == i && hover_del_;
                    const bool d_prs = press_ == i && press_del_;
                    if (d_hov || d_prs) {
                        theme::box(g, float(dr.left), float(dr.top), float(del_size), float(del_size),
                                   7.f, d_prs ? 0x58e05a4f : 0x38e05a4f);
                    }
                    theme::draw_close_x(g, float(dr.left + dr.right) / 2.f, float(dr.top + dr.bottom) / 2.f,
                                        4.0f, (d_hov || d_prs) ? theme::coral : theme::muted, 1.5f);
                }
            }

            const RECT ar = row_rect_dp(add_index());
            if (!items_.empty()) {
                Pen sep(0x38cfc4dc, 1.0f);
                g.DrawLine(&sep, float(pad + 6), float(ar.top - 5), float(menu_w_ - pad - 6), float(ar.top - 5));
            }
            const bool a_hov = hover_ == add_index();
            const bool a_prs = press_ == add_index();
            if (a_hov || a_prs) {
                theme::box(g, float(ar.left), float(ar.top), float(ar.right - ar.left),
                           float(ar.bottom - ar.top), 10.f, a_prs ? 0x3cc38d94 : 0x2ac38d94);
            }
            theme::label(g, L"+ 添加自定义服务器…", float(ar.left + 12), float(ar.top),
                         float(ar.right - ar.left - 24), float(ar.bottom - ar.top),
                         13.5f, a_hov || a_prs ? theme::white : theme::accent, true,
                         StringAlignmentNear, L"Microsoft YaHei UI", false);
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
            int h = -1;
            bool hd = false;
            hit_test(pt, h, hd);
            if (h != hover_ || hd != hover_del_) {
                hover_ = h;
                hover_del_ = hd;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            hover_ = -1;
            hover_del_ = false;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            hit_test(pt, press_, press_del_);
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            const int p = press_;
            const bool pd = press_del_;
            press_ = -1;
            press_del_ = false;
            if (GetCapture() == hwnd_) ReleaseCapture();
            int h = -1;
            bool hd = false;
            hit_test(pt, h, hd);
            InvalidateRect(hwnd_, nullptr, FALSE);
            if (p >= 0 && p == h && pd == hd) {
                if (h == add_index()) {
                    chosen_ = L"__add__";
                } else {
                    chosen_ = items_[h].id;
                    delete_requested_ = hd;
                }
                closed_ = true;
                DestroyWindow(hwnd_);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (press_ != -1) {
                press_ = -1;
                press_del_ = false;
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
                const int count = add_index() + 1;
                if (hover_ < 0) hover_ = 0;
                else hover_ = (hover_ + (w == VK_DOWN ? 1 : count - 1)) % count;
                hover_del_ = false;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (w == VK_RETURN && hover_ >= 0) {
                chosen_ = hover_ == add_index() ? L"__add__" : items_[hover_].id;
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
    ServerMenu(HWND owner, UINT dpi, std::vector<ServerItem> items, std::wstring current_id)
        : owner_(owner), dpi_(dpi), items_(std::move(items)), current_id_(std::move(current_id)) {}

    std::wstring show(HINSTANCE instance, const RECT& anchor, bool* delete_requested) {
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
        menu_w_ = std::max(280, dp_inv(anchor.right - anchor.left));
        const int items_h = items_.empty() ? 0 : int(items_.size()) * row_h + (int(items_.size()) - 1) * row_gap;
        menu_h_ = pad * 2 + items_h + (items_.empty() ? 0 : 10) + add_h;

        const int pw = px(menu_w_), ph = px(menu_h_);
        const int gap = px(6);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfo(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &mi);
        const int x = anchor.left;
        int y = anchor.bottom + gap;
        if (y + ph > mi.rcWork.bottom) y = std::max(int(mi.rcWork.top), int(anchor.top - gap - ph));

        hwnd_ = CreateWindowExW(WS_EX_TOPMOST, cls_name, L"", WS_POPUP | WS_CLIPCHILDREN,
                                x, y, pw, ph, owner_, nullptr, instance, this);
        if (!hwnd_) return {};
        theme::apply_rounded_region(hwnd_, pw, ph, px(28));
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        SetFocus(hwnd_);
        theme::run_modal_loop(closed_);
        if (delete_requested) *delete_requested = delete_requested_;
        return chosen_;
    }
};

class ServerDialog {
    static constexpr int dlg_w = 428, dlg_h = 376;
    enum HitKind { hit_none = 0, hit_close, hit_cancel, hit_save };

    HWND owner_{};
    HWND hwnd_{};
    UINT dpi_ = 96;
    HWND name_edit_{};
    HWND host_edit_{};
    HWND port_edit_{};
    HWND pin_edit_{};
    HFONT edit_font_{};
    HBRUSH edit_brush_{};
    int hit_ = hit_none, press_ = hit_none;
    bool closed_ = false;
    std::wstring error_;
    std::optional<CustomServerInput> result_;

    int px(int n) const { return MulDiv(n, dpi_, 96); }
    int dp_inv(int p) const { return MulDiv(p, 96, dpi_); }

    int hit_test(POINT client_pt) const {
        const int x = dp_inv(client_pt.x), y = dp_inv(client_pt.y);
        if (x >= dlg_w - 48 && x <= dlg_w - 14 && y >= 14 && y <= 48) return hit_close;
        if (y >= dlg_h - 62 && y <= dlg_h - 22) {
            if (x >= 24 && x <= 144) return hit_cancel;
            if (x >= dlg_w - 168 && x <= dlg_w - 24) return hit_save;
        }
        return hit_none;
    }

    void cleanup_gdi() {
        if (edit_font_) { DeleteObject(edit_font_); edit_font_ = nullptr; }
        if (edit_brush_) { DeleteObject(edit_brush_); edit_brush_ = nullptr; }
    }

    void try_submit() {
        const std::wstring name = trim_wide(read_edit_text(name_edit_));
        const std::string host = trim_ascii(wide_to_utf8(read_edit_text(host_edit_)));
        const std::string port_str = trim_ascii(wide_to_utf8(read_edit_text(port_edit_)));
        const std::string pin = trim_ascii(wide_to_utf8(read_edit_text(pin_edit_)));

        if (host.empty()) {
            error_ = L"请输入服务器域名或 IPv4 地址。";
            SetFocus(host_edit_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (!valid_host(host)) {
            error_ = L"服务器地址仅支持域名或 IPv4 地址。";
            SetFocus(host_edit_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        int port = 0;
        if (port_str.empty() || !std::all_of(port_str.begin(), port_str.end(),
                                             [](unsigned char c) { return std::isdigit(c); })) {
            error_ = L"端口必须是 1 到 65535 之间的整数。";
            SetFocus(port_edit_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        try { port = std::stoi(port_str); } catch (...) { port = 0; }
        if (port < 1 || port > 65535) {
            error_ = L"端口必须是 1 到 65535 之间的整数。";
            SetFocus(port_edit_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (!pin.empty() && !valid_pin(pin)) {
            error_ = L"CA 指纹需为 44 位 SHA-256 Base64，或留空。";
            SetFocus(pin_edit_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        result_ = CustomServerInput{name, host, port, pin};
        closed_ = true;
        DestroyWindow(hwnd_);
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

            theme::label(g, L"配置信令服务器", 24.f, 18.f, float(dlg_w - 76), 30.f, 18.f,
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

            auto field_box = [&](float x, float y, float w, float h) {
                theme::box(g, x, y, w, h, 9.f, 0xff1a1a3e);
                theme::box(g, x + 0.5f, y + 0.5f, w - 1.f, h - 1.f, 9.f, theme::field_rim, 1.0f);
            };

            theme::label(g, L"名称（可选，如：我的服务器）", 24.f, 56.f, 380.f, 18.f,
                         12.f, theme::label_mist, false, StringAlignmentNear, L"Microsoft YaHei UI", false);
            field_box(24.f, 78.f, 380.f, 34.f);

            theme::label(g, L"服务器地址（域名或 IPv4）", 24.f, 124.f, 264.f, 18.f,
                         12.f, theme::label_mist, false, StringAlignmentNear, L"Microsoft YaHei UI", false);
            field_box(24.f, 146.f, 266.f, 34.f);

            theme::label(g, L"端口", 302.f, 124.f, 102.f, 18.f,
                         12.f, theme::label_mist, false, StringAlignmentNear, L"Microsoft YaHei UI", false);
            field_box(302.f, 146.f, 102.f, 34.f);

            theme::label(g, L"根证书 SHA-256 指纹（可选，留空使用系统证书）", 24.f, 192.f, 380.f, 18.f,
                         12.f, theme::label_mist, false, StringAlignmentNear, L"Microsoft YaHei UI", false);
            field_box(24.f, 214.f, 380.f, 34.f);

            if (!error_.empty()) {
                theme::label(g, error_, 24.f, 258.f, 380.f, 28.f, 12.5f,
                             theme::coral, false, StringAlignmentNear, L"Microsoft YaHei UI", false);
            } else {
                theme::label(g, L"需与平板端配置同一信令服务器；仅保存在本机。", 24.f, 258.f, 380.f, 28.f,
                             12.f, theme::muted, false, StringAlignmentNear, L"Microsoft YaHei UI", false);
            }

            Pen foot_div(0x38cfc4dc, 1.0f);
            g.DrawLine(&foot_div, 24.f, float(dlg_h - 76), float(dlg_w - 24), float(dlg_h - 76));

            {
                const bool hov = hit_ == hit_cancel;
                const bool prs = press_ == hit_cancel;
                theme::box(g, 24.f, float(dlg_h - 62), 120.f, 40.f, 20.f,
                           prs ? 0x38c38d94 : hov ? 0x28c38d94 : 0x1e645879);
                theme::box(g, 24.f, float(dlg_h - 62), 120.f, 40.f, 20.f, 0x55d4a574, 1.0f);
                theme::label(g, L"取消", 24.f, float(dlg_h - 62), 120.f, 40.f,
                             14.f, theme::paper, true, StringAlignmentCenter, L"Microsoft YaHei UI", false);
            }
            {
                const bool hov = hit_ == hit_save;
                const bool prs = press_ == hit_save;
                const ARGB top = prs ? 0xffd4a574 : hov ? 0xfff5d7a8 : theme::gold_top;
                const ARGB bot = prs ? 0xffbf8c5a : hov ? 0xffe8be8c : theme::gold_bot;
                theme::grad_box(g, float(dlg_w - 168), float(dlg_h - 62), 144.f, 40.f, 20.f,
                                top, bot, 1.0f, theme::gold_rim);
                theme::label(g, L"保存并连接", float(dlg_w - 168), float(dlg_h - 62), 144.f, 40.f,
                             14.f, theme::gold_ink, true, StringAlignmentCenter, L"Microsoft YaHei UI", false);
            }
        }
        Graphics(dc).DrawImage(&bmp, 0, 0, pw, ph);
    }

    LRESULT message(UINT msg, WPARAM w, LPARAM l) {
        switch (msg) {
        case WM_CREATE: {
            edit_brush_ = CreateSolidBrush(RGB(0x1A, 0x1A, 0x3E));
            edit_font_ = CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
            auto make_edit = [&](int x, int y, int w_dp, DWORD extra = 0, const wchar_t* initial = L"") {
                HWND h = CreateWindowExW(0, L"EDIT", initial,
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | extra,
                                         px(x), px(y), px(w_dp), px(22), hwnd_, nullptr, nullptr, nullptr);
                if (h && edit_font_) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(edit_font_), TRUE);
                return h;
            };
            name_edit_ = make_edit(34, 84, 360);
            host_edit_ = make_edit(34, 152, 246);
            port_edit_ = make_edit(312, 152, 82, ES_NUMBER, L"9090");
            pin_edit_ = make_edit(34, 220, 360);
            SendMessageW(name_edit_, EM_LIMITTEXT, 40, 0);
            SendMessageW(host_edit_, EM_LIMITTEXT, 253, 0);
            SendMessageW(port_edit_, EM_LIMITTEXT, 5, 0);
            SendMessageW(pin_edit_, EM_LIMITTEXT, 64, 0);
            return 0;
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(w);
            SetTextColor(hdc, RGB(0xF8, 0xE7, 0xD5));
            SetBkColor(hdc, RGB(0x1A, 0x1A, 0x3E));
            return reinterpret_cast<LRESULT>(edit_brush_);
        }
        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd_, &pt);
                if (hit_test(pt) != hit_none) {
                    SetCursor(LoadCursor(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            break;
        case WM_MOUSEMOVE: {
            POINT pt{static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
            const int h = hit_test(pt);
            if (h != hit_) { hit_ = h; InvalidateRect(hwnd_, nullptr, FALSE); }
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
            if (press_ != hit_none) { SetCapture(hwnd_); InvalidateRect(hwnd_, nullptr, FALSE); }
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
                if (h == hit_save) try_submit();
                else { closed_ = true; DestroyWindow(hwnd_); }
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (press_ != hit_none) { press_ = hit_none; InvalidateRect(hwnd_, nullptr, FALSE); }
            return 0;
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
        case WM_DESTROY:
            cleanup_gdi();
            return 0;
        case WM_NCDESTROY:
            closed_ = true;
            return 0;
        }
        return DefWindowProc(hwnd_, msg, w, l);
    }

    static LRESULT CALLBACK dispatch(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<ServerDialog*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<ServerDialog*>(reinterpret_cast<CREATESTRUCT*>(l)->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return self ? self->message(msg, w, l) : DefWindowProc(hwnd, msg, w, l);
    }

public:
    ServerDialog(HWND owner, UINT dpi) : owner_(owner), dpi_(dpi) {}
    ~ServerDialog() { cleanup_gdi(); }

    std::optional<CustomServerInput> show_modal(HINSTANCE instance) {
        constexpr wchar_t cls_name[] = L"Sailframe.ServerDialog";
        static bool registered = false;
        if (!registered) {
            WNDCLASSW wc{};
            wc.hInstance = instance;
            wc.lpfnWndProc = dispatch;
            wc.lpszClassName = cls_name;
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            if (!RegisterClassW(&wc)) return std::nullopt;
            registered = true;
        }
        RECT rc{};
        GetWindowRect(owner_, &rc);
        const int pw = px(dlg_w), ph = px(dlg_h);
        const int x = rc.left + (rc.right - rc.left - pw) / 2;
        const int y = rc.top + (rc.bottom - rc.top - ph) / 2;
        hwnd_ = CreateWindowExW(0, cls_name, L"配置信令服务器", WS_POPUP | WS_CLIPCHILDREN,
                                x, y, pw, ph, owner_, nullptr, instance, this);
        if (!hwnd_) return std::nullopt;
        theme::apply_rounded_region(hwnd_, pw, ph, px(40));
        EnableWindow(owner_, FALSE);
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        SetFocus(host_edit_ ? host_edit_ : hwnd_);

        MSG msg{};
        while (!closed_) {
            const BOOL status = GetMessageW(&msg, nullptr, 0, 0);
            if (status <= 0) {
                if (status == 0) PostQuitMessage(static_cast<int>(msg.wParam));
                break;
            }
            if (msg.message == WM_KEYDOWN && hwnd_ && IsWindow(hwnd_)) {
                if (msg.wParam == VK_ESCAPE) {
                    closed_ = true;
                    DestroyWindow(hwnd_);
                    continue;
                }
                if (msg.wParam == VK_RETURN && !(msg.lParam & (1 << 30))) {
                    try_submit();
                    continue;
                }
                if (msg.wParam == VK_TAB) {
                    const std::array<HWND, 4> edits{name_edit_, host_edit_, port_edit_, pin_edit_};
                    const HWND current = GetFocus();
                    int idx = -1;
                    for (int i = 0; i < int(edits.size()); ++i)
                        if (edits[i] == current) idx = i;
                    const int step = GetKeyState(VK_SHIFT) < 0 ? 3 : 1;
                    const int next = idx < 0 ? 0 : (idx + step) % int(edits.size());
                    SetFocus(edits[next]);
                    SendMessageW(edits[next], EM_SETSEL, 0, -1);
                    continue;
                }
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        EnableWindow(owner_, TRUE);
        SetForegroundWindow(owner_);
        return result_;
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

            Pen foot_div(0x38cfc4dc, 1.0f);
            g.DrawLine(&foot_div, 24.f, float(dlg_h - 76), float(dlg_w - 24), float(dlg_h - 76));

            {
                const bool hov = hit_ == hit_cancel;
                const bool prs = press_ == hit_cancel;
                theme::box(g, 24.f, float(dlg_h - 62), 120.f, 40.f, 20.f,
                           prs ? 0x38c38d94 : hov ? 0x28c38d94 : 0x1e645879);
                theme::box(g, 24.f, float(dlg_h - 62), 120.f, 40.f, 20.f, 0x55d4a574, 1.0f);
                theme::label(g, L"取消", 24.f, float(dlg_h - 62), 120.f, 40.f,
                             14.f, theme::paper, true, StringAlignmentCenter, L"Microsoft YaHei UI", false);
            }
            {
                const bool hov = hit_ == hit_confirm;
                const bool prs = press_ == hit_confirm;
                const ARGB fill = prs ? theme::danger_press : hov ? theme::danger_hover : theme::danger_fill;
                theme::box(g, float(dlg_w - 156), float(dlg_h - 62), 132.f, 40.f, 20.f, fill);
                theme::box(g, float(dlg_w - 156), float(dlg_h - 62), 132.f, 40.f, 20.f,
                           theme::danger_rim, 1.0f);
                theme::label(g, confirm_text_, float(dlg_w - 156), float(dlg_h - 62), 132.f, 40.f,
                             14.f, 0xfff4ced5, true, StringAlignmentCenter, L"Microsoft YaHei UI", false);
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
class SettingsMenu {
    struct Item {
        UINT id;
        const wchar_t* label;
        bool checkable;
        bool checked;
        bool enabled;
    };
    static constexpr int pad = 8, row_h = 40, row_gap = 4, menu_w = 232;
    std::array<Item, 5> items_;
    HWND owner_{};
    HWND hwnd_{};
    UINT dpi_ = 96;
    UINT chosen_ = 0;
    int menu_h_ = pad * 2 + row_h * 5 + row_gap * 4 + 9;
    int hover_ = -1;
    int press_ = -1;
    bool closed_ = false;

    int px(int n) const { return MulDiv(n, dpi_, 96); }
    int dp_inv(int p) const { return MulDiv(p, 96, dpi_); }

    int row_top(int i) const {
        return pad + i * (row_h + row_gap) + (i >= 2 ? 9 : 0);
    }

    int hit_row(POINT pt) const {
        const int x = dp_inv(pt.x), y = dp_inv(pt.y);
        if (x < pad || x > menu_w - pad) return -1;
        for (int i = 0; i < int(items_.size()); ++i) {
            const int ry = row_top(i);
            if (y >= ry && y < ry + row_h) return items_[i].enabled ? i : -1;
        }
        return -1;
    }

    void paint(HDC dc) const {
        const int pw = px(menu_w), ph = px(menu_h_);
        Bitmap bmp(pw, ph, PixelFormat32bppRGB);
        {
            Graphics g(&bmp);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            g.ScaleTransform(dpi_ / 96.f, dpi_ / 96.f);

            LinearGradientBrush bg(PointF{0.f, 0.f}, PointF{0.f, float(menu_h_)},
                                   Color(theme::popup_top), Color(theme::popup_bot));
            g.FillRectangle(&bg, 0, 0, menu_w, menu_h_);
            GraphicsPath rim_path;
            theme::add_rounded(rim_path, 0.7f, 0.7f, float(menu_w) - 1.4f, float(menu_h_) - 1.4f, 13.f);
            Pen rim(theme::popup_rim, 1.1f);
            g.DrawPath(&rim, &rim_path);

            for (int i = 0; i < int(items_.size()); ++i) {
                const auto& item = items_[i];
                const float ry = float(row_top(i));
                const float rw = float(menu_w - pad * 2);
                if (i == 2) {
                    Pen sep(0x38cfc4dc, 1.0f);
                    g.DrawLine(&sep, float(pad + 10), ry - 5.f, float(menu_w - pad - 10), ry - 5.f);
                }
                if (item.enabled && (hover_ == i || press_ == i)) {
                    theme::box(g, float(pad), ry, rw, float(row_h), 10.f,
                               press_ == i ? 0x3cc38d94 : 0x2ac38d94);
                }
                const ARGB fg = !item.enabled ? 0x66d4cdd5 : (item.checked ? theme::white : theme::paper);
                theme::label(g, item.label, float(pad + 12), ry, rw - 42.f, float(row_h),
                             13.5f, fg, item.checked, StringAlignmentNear,
                             L"Microsoft YaHei UI", false);
                if (item.checkable && item.checked) {
                    Pen ck(theme::accent, 2.0f);
                    ck.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                    ck.SetLineJoin(LineJoinRound);
                    const float cx = float(menu_w - pad - 20), cy = ry + float(row_h) / 2.f;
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
            if (p >= 0 && p == h && items_[p].enabled) {
                chosen_ = items_[p].id;
                closed_ = true;
                DestroyWindow(hwnd_);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            press_ = -1;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_KEYDOWN:
            if (w == VK_ESCAPE) {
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
        auto* self = reinterpret_cast<SettingsMenu*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<SettingsMenu*>(reinterpret_cast<CREATESTRUCT*>(l)->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return self ? self->message(msg, w, l) : DefWindowProc(hwnd, msg, w, l);
    }

public:
    SettingsMenu(HWND owner, UINT dpi, bool connected, bool autostart_on, bool silent_on,
                 bool bypass_proxy_on)
        : owner_(owner), dpi_(dpi),
          items_{{
              {cmd_send_file, L"发送文件到设备…", false, false, connected},
              {cmd_open_downloads, L"打开接收目录", false, false, true},
              {cmd_autostart, L"开机自启", true, autostart_on, true},
              {cmd_autostart_silent, L"开机静默启动", true, silent_on, true},
              {cmd_bypass_proxy, L"绕过代理（直连物理网卡）", true, bypass_proxy_on, true},
          }} {}

    UINT show(HINSTANCE instance, const RECT& anchor) {
        constexpr wchar_t cls_name[] = L"Sailframe.SettingsMenu";
        static bool registered = false;
        if (!registered) {
            WNDCLASSW wc{};
            wc.hInstance = instance;
            wc.lpfnWndProc = dispatch;
            wc.lpszClassName = cls_name;
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            if (!RegisterClassW(&wc)) return 0;
            registered = true;
        }
        const int pw = px(menu_w), ph = px(menu_h_);
        const int gap = px(6);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfo(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &mi);
        int x = anchor.right - pw;
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        int y = anchor.bottom + gap;
        if (y + ph > mi.rcWork.bottom) y = anchor.top - gap - ph;

        hwnd_ = CreateWindowExW(WS_EX_TOPMOST, cls_name, L"", WS_POPUP | WS_CLIPCHILDREN,
                                x, y, pw, ph, owner_, nullptr, instance, this);
        if (!hwnd_) return 0;
        theme::apply_rounded_region(hwnd_, pw, ph, px(28));
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        SetFocus(hwnd_);
        theme::run_modal_loop(closed_);
        return chosen_;
    }
};

} // namespace

std::wstring show_server_menu(HWND owner, HINSTANCE instance, UINT dpi, const RECT& anchor,
                              const std::vector<ServerItem>& items,
                              const std::wstring& current_id,
                              bool* delete_requested) {
    ServerMenu menu(owner, dpi, items, current_id);
    return menu.show(instance, anchor, delete_requested);
}

std::optional<CustomServerInput> show_server_dialog(HWND owner, HINSTANCE instance, UINT dpi) {
    ServerDialog dlg(owner, dpi);
    return dlg.show_modal(instance);
}

bool show_confirm_dialog(HWND owner, HINSTANCE instance, UINT dpi,
                         const std::wstring& title, const std::wstring& body,
                         const std::wstring& confirm_text) {
    ConfirmDialog dlg(owner, dpi, title, body, confirm_text);
    return dlg.show_modal(instance);
}

UINT show_settings_menu(HWND owner, HINSTANCE instance, UINT dpi,
                        const RECT& anchor, bool connected,
                        bool autostart_on, bool silent_on,
                        bool bypass_proxy_on) {
    SettingsMenu menu(owner, dpi, connected, autostart_on, silent_on, bypass_proxy_on);
    return menu.show(instance, anchor);
}
} // namespace sailframe::ui