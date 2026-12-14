#include "panel.h"
#include "theme.h"
#include <algorithm>
#include <array>

namespace sailframe::ui {
using namespace Gdiplus;
namespace {
constexpr int row = 71, edge = left + form_width;
constexpr int fields_y = 182, id_y = fields_y, password_y = fields_y + row, button_h = 48;
constexpr int icon_size = 38, icon_x = edge - 48;

std::wstring grouped(const std::wstring& id) {
    return id.size() == 9 ? id.substr(0, 3) + L" " + id.substr(3, 3) + L" " + id.substr(6) : id;
}

std::wstring server_short(const View& v) {
    if (!v.server_name.empty()) return v.server_name;
    if (!v.server.empty()) return v.server;
    return L"点击配置";
}

void devices(Graphics& g) {
    Pen pen(theme::muted, 2.2f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    theme::box(g, 2, 1, 52, 34, 5, theme::muted, 2.2f);
    g.DrawLine(&pen, 28, 35, 28, 42);
    g.DrawLine(&pen, 18, 42, 38, 42);
    theme::box(g, 72, 6, 28, 37, 5, theme::muted, 2.2f);
    g.DrawLine(&pen, 83, 38, 89, 38);
    SolidBrush dot(theme::sky);
    for (int i = 0; i < 4; ++i) g.FillEllipse(&dot, 41 + i * 8, 17, 3, 3);
}

void brand_mark(Graphics& g, float x, float y) {
    auto state = g.Save();
    g.TranslateTransform(x, y);
    g.ScaleTransform(0.75f, 0.75f);
    SolidBrush sun(0xffffcf7d);
    g.FillEllipse(&sun, 7.5f, 7.5f, 9.0f, 9.0f);
    SolidBrush sail(0xfffcf8f0);
    PointF main_sail[] = {{9.f, 29.f}, {35.f, 4.f}, {25.f, 29.f}, {9.f, 32.f}};
    g.FillPolygon(&sail, main_sail, 4);
    SolidBrush warm_jib(0xfff28b54);
    PointF jib[] = {{29.f, 28.f}, {36.f, 8.f}, {40.f, 23.f}, {29.f, 28.f}};
    g.FillPolygon(&warm_jib, jib, 4);
    GraphicsPath hull;
    hull.AddBezier(4.f, 35.f, 13.f, 34.f, 20.f, 37.f, 28.f, 34.f);
    hull.AddBezier(28.f, 34.f, 34.f, 32.f, 40.f, 29.f, 45.f, 27.f);
    hull.AddBezier(45.f, 27.f, 41.f, 37.f, 35.f, 42.f, 23.f, 42.f);
    hull.AddBezier(23.f, 42.f, 15.f, 42.f, 9.f, 40.f, 4.f, 35.f);
    hull.CloseFigure();
    g.FillPath(&sail, &hull);
    g.Restore(state);
    theme::label(g, L"Sailframe", x + 42.f, y - 2.f, 180.f, 40.f, 23.f,
                 theme::white, true, StringAlignmentNear, L"Segoe UI");
}

void pill(Graphics& g, int x, int y, const std::wstring& text,
          ARGB dot_color, ARGB fg, ARGB bg, ARGB rim) {
    Font face(L"Microsoft YaHei UI", 12.f, FontStyleBold, UnitPixel);
    StringFormat format(StringFormatFlagsNoWrap);
    RectF measured{};
    g.MeasureString(text.c_str(), int(text.size()), &face, PointF{0.f, 0.f}, &format, &measured);
    const float w = std::min(float(form_width), measured.Width + 32.f);
    const float h = 26.f;
    theme::box(g, float(x), float(y), w, h, 13.f, bg);
    theme::box(g, float(x) + 0.5f, float(y) + 0.5f, w - 1.f, h - 1.f, 12.5f, rim, 1.0f);
    SolidBrush halo((dot_color & 0x00ffffffu) | 0x48000000u);
    g.FillEllipse(&halo, float(x) + 8.f, float(y) + 7.5f, 11.f, 11.f);
    SolidBrush dot(dot_color);
    g.FillEllipse(&dot, float(x) + 10.f, float(y) + 9.5f, 7.f, 7.f);
    SolidBrush brush(fg);
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    format.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(text.c_str(), int(text.size()), &face,
                 RectF{float(x) + 22.f, float(y), w - 30.f, h}, &format, &brush);
}

void eye(Graphics& g, bool visible, ARGB color) {
    Pen pen(color, 1.7f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawBezier(&pen, 9, 19, 13, 10, 25, 10, 29, 19);
    g.DrawBezier(&pen, 9, 19, 13, 28, 25, 28, 29, 19);
    g.DrawEllipse(&pen, 16, 16, 6, 6);
    if (visible) g.DrawLine(&pen, 11, 11, 27, 27);
}

void copy_icon(Graphics& g, Feedback feedback, ARGB color) {
    Pen pen(feedback == Feedback::copied ? theme::accent : color, 1.7f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    if (feedback == Feedback::copied) {
        g.DrawLine(&pen, 12, 19, 17, 24);
        g.DrawLine(&pen, 17, 24, 26, 14);
    } else {
        g.DrawArc(&pen, 11, 10, 5, 5, 180, 90);
        g.DrawLine(&pen, 11, 13, 11, 22);
        g.DrawLine(&pen, 14, 10, 23, 10);
        theme::box(g, 15, 14, 12, 14, 2.5f, color, 1.7f);
    }
}
} // namespace

std::wstring format_elapsed(int sec) {
    if (sec < 0) return L"";
    const int h = sec / 3600;
    const int m = (sec % 3600) / 60;
    const int s = sec % 60;
    wchar_t buf[32]{};
    if (h > 0) swprintf_s(buf, L"%d:%02d:%02d", h, m, s);
    else swprintf_s(buf, L"%02d:%02d", m, s);
    return buf;
}

RECT Panel::bounds(Control control) const {
    switch (control) {
    case copy_id: return {icon_x, id_y + 16, icon_x + icon_size, id_y + 16 + icon_size};
    case reveal: return {icon_x, password_y + 16, icon_x + icon_size, password_y + 16 + icon_size};
    case server_select:
        if (view.phase == Phase::waiting) return {left, 350, edge, 396};
        if (view.phase == Phase::active) return {left, 354, edge, 400};
        if (view.phase == Phase::request) return {left, 376, edge, 422};
        return {left, 326, edge, 372};
    case decline: return {edge - 108, 304, edge, 304 + button_h};
    case primary:
        if (view.phase == Phase::request) return {left, 304, edge - 118, 304 + button_h};
        if (view.phase == Phase::active) return {left, 416, edge, 416 + button_h};
        return {left, 388, edge, 388 + button_h};
    case clear_trust:
        if (view.phase == Phase::waiting) return {left, 422, left + 168, 454};
        return {left, 450, left + 168, 482};
    }
    return {};
}

const wchar_t* Panel::caption(Control control) const {
    switch (control) {
    case copy_id: return view.phase == Phase::waiting ? L"复制本机 ID" : nullptr;
    case reveal: return view.phase == Phase::waiting ? (visible ? L"隐藏密码" : L"显示密码") : nullptr;
    case decline: return view.phase == Phase::request ? L"拒绝" : nullptr;
    case clear_trust:
        if (view.server_id.empty() ||
            (view.phase != Phase::idle && view.phase != Phase::waiting && view.phase != Phase::error))
            return nullptr;
        if (feedback == Feedback::trust_cleared) return L"可信设备已清除";
        if (feedback == Feedback::trust_failed) return L"清除失败，请重试";
        return L"清除可信设备";
    case server_select: return L"切换服务器";
    case primary:
        switch (view.phase) {
        case Phase::idle: return view.server_id.empty() ? L"配置服务器" : L"允许连接";
        case Phase::starting: return L"取消";
        case Phase::waiting: return nullptr;
        case Phase::request: return view.trustable ? L"同意并信任" : L"同意连接";
        case Phase::active: return L"断开连接";
        case Phase::stopping: return nullptr;
        case Phase::error: return L"重试";
        }
    }
    return nullptr;
}

void Panel::paint_glass(Graphics& g) const {
    for (int i = 0; i < 3; ++i) {
        const float pad = float(3 - i) * 2.5f;
        const ARGB tone = i == 0 ? 0x0e040c14 : (i == 1 ? 0x18040c14 : 0x28040c14);
        theme::box(g, float(card_x) - pad, float(card_y) - pad + 4.f,
                   float(card_w) + pad * 2.f, float(card_h) + pad * 2.f, 30.f + pad, tone);
    }

    GraphicsPath glass_path;
    theme::add_rounded(glass_path, float(card_x), float(card_y), float(card_w), float(card_h), 30.f);
    {
        LinearGradientBrush tint(PointF{float(card_x), float(card_y)},
                                 PointF{float(card_x + card_w), float(card_y + card_h)},
                                 Color(0x46152a3d), Color(0x68091725));
        g.FillPath(&tint, &glass_path);
    }
    {
        auto state = g.Save();
        g.SetClip(&glass_path);
        GraphicsPath tl;
        tl.AddEllipse(float(card_x - 70), float(card_y - 60), 320.f, 210.f);
        PathGradientBrush tl_brush(&tl);
        tl_brush.SetCenterColor(Color(0x28ffe2b2));
        Color tl_edge(0x00ffe2b2);
        int one = 1;
        tl_brush.SetSurroundColors(&tl_edge, &one);
        g.FillEllipse(&tl_brush, float(card_x - 70), float(card_y - 60), 320.f, 210.f);

        GraphicsPath br;
        br.AddEllipse(float(card_x + card_w - 220), float(card_y + card_h - 140), 300.f, 200.f);
        PathGradientBrush br_brush(&br);
        br_brush.SetCenterColor(Color(0x1e6eaee0));
        Color br_edge(0x006eaee0);
        br_brush.SetSurroundColors(&br_edge, &one);
        g.FillEllipse(&br_brush, float(card_x + card_w - 220), float(card_y + card_h - 140), 300.f, 200.f);
        g.Restore(state);
    }

    {
        LinearGradientBrush rim(PointF{float(card_x), float(card_y)},
                                PointF{float(card_x + card_w), float(card_y + card_h)},
                                Color(0xccffeed4), Color(0x7898c0dc));
        Color cols[] = {Color(0xccffeed4), Color(0x36d8e6f2), Color(0x26b4cfe6), Color(0x7898c0dc)};
        REAL pos[] = {0.0f, 0.28f, 0.68f, 1.0f};
        rim.SetInterpolationColors(cols, pos, 4);
        Pen pen(&rim, 1.4f);
        theme::box(g, float(card_x) + 0.5f, float(card_y) + 0.5f,
                   float(card_w) - 1.f, float(card_h) - 1.f, 30.f, 0x2ce6eff7, 1.0f);
        GraphicsPath rim_path;
        theme::add_rounded(rim_path, float(card_x) + 0.8f, float(card_y) + 0.8f,
                           float(card_w) - 1.6f, float(card_h) - 1.6f, 29.5f);
        g.DrawPath(&pen, &rim_path);
    }

    brand_mark(g, 34.f, 28.f);
}

void Panel::button(Graphics& g, Control control, bool hover, bool pressed, bool focus) const {
    auto b = bounds(control);
    const float w = float(b.right - b.left), h = float(b.bottom - b.top);
    if (control == copy_id || control == reveal) {
        // Match the enclosing field_pair translucent tint seamlessly; render icon only.
        SolidBrush match_field(theme::field_fill);
        g.FillRectangle(&match_field, -1.f, -1.f, w + 2.f, h + 2.f);
        if (focus) theme::box(g, 3.f, 3.f, w - 6.f, h - 6.f, 9.f, 0x70f5c982, 1.0f);
        const ARGB icon_col = (hover || pressed) ? theme::white : 0xb8d4e2ee;
        if (control == copy_id) copy_icon(g, feedback, icon_col);
        else eye(g, visible, icon_col);
        return;
    }

    if (control == server_select) {
        const ARGB fill = pressed ? 0x820c2032 : hover ? 0x780d2234 : theme::field_fill;
        const ARGB rim_col = (hover || pressed) ? 0x6cf5c982 : focus ? 0x80f5c982 : theme::field_rim;
        const ARGB lbl_col = (hover || pressed) ? theme::white : theme::muted;
        theme::box(g, 0.f, 0.f, w, h, 14.f, fill);
        theme::box(g, 0.5f, 0.5f, w - 1.f, h - 1.f, 13.5f, rim_col, 1.0f);
        Pen sicon(lbl_col, 1.4f);
        for (int row_y : {16, 24}) {
            theme::box(g, 14.f, float(row_y), 16.f, 6.f, 1.5f, lbl_col, 1.4f);
            g.DrawLine(&sicon, 17, row_y + 3, 19, row_y + 3);
        }
        theme::label(g, L"当前服务器", 38.f, 0.f, 88.f, h, 13.f, lbl_col);
        theme::label(g, server_short(view), 128.f, 0.f, w - 156.f, h, 13.f, theme::white, true);
        Pen chev(theme::white, 1.6f);
        chev.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        const float cx = w - 22.f, cy = h / 2.f - 2.f;
        g.DrawLine(&chev, cx, cy, cx + 4.f, cy + 4.f);
        g.DrawLine(&chev, cx + 4.f, cy + 4.f, cx + 8.f, cy);
        return;
    }

    if (control == clear_trust) {
        theme::shield_icon(g, 4, 9);
        if (const auto* text = caption(control)) {
            const ARGB color = feedback == Feedback::trust_cleared ? theme::accent
                             : feedback == Feedback::trust_failed ? theme::coral
                             : (hover || pressed || focus) ? theme::white : theme::label_mist;
            theme::label(g, text, 24.f, 0.f, w - 26.f, h, 12.f, color);
            if (hover || pressed || focus) {
                Font face(L"Microsoft YaHei UI", 12.f, FontStyleRegular, UnitPixel);
                StringFormat format(StringFormatFlagsNoWrap);
                RectF measured{};
                g.MeasureString(text, -1, &face, PointF{0.f, 0.f}, &format, &measured);
                const float line_end = std::min(w - 4.f, 24.f + measured.Width);
                Pen ul(color, 1.0f);
                g.DrawLine(&ul, 24.f, h - 6.f, line_end, h - 6.f);
            }
        }
        return;
    }

    const auto* text = caption(control);
    if (!text) return;

    if (control == primary) {
        if (view.phase == Phase::active) {
            const ARGB fill = pressed ? theme::danger_press : hover ? theme::danger_hover : theme::danger_fill;
            theme::box(g, 0, 0, w, h, 13.f, fill);
            theme::box(g, 0.5f, 0.5f, w - 1.f, h - 1.f, 13.f, focus ? 0xccffffff : theme::danger_rim, 1.0f);
            theme::label(g, text, 0.f, 0.f, w, h, 15.f, theme::white, true, StringAlignmentCenter);
        } else if (view.phase == Phase::idle || view.phase == Phase::request || view.phase == Phase::error) {
            const ARGB t = pressed ? 0xffe8c688 : hover ? 0xfffff0cd : theme::gold_top;
            const ARGB b_col = pressed ? 0xffdba963 : hover ? 0xfff6cc8c : theme::gold_bot;
            theme::grad_box(g, 0, 0, w, h, 13.f, t, b_col, 1.0f, theme::gold_rim);
            if (focus) theme::box(g, 3.f, 3.f, w - 6.f, h - 6.f, 10.f, 0x70132330, 1.0f);
            theme::label(g, text, 0.f, 0.f, w, h, 15.f, theme::gold_ink, true,
                         StringAlignmentCenter, L"Microsoft YaHei UI", false);
        } else {
            const ARGB t = pressed ? 0x4ae6eff7 : hover ? 0x36e6eff7 : 0x22e6eff7;
            const ARGB b_col = pressed ? 0x560a1826 : hover ? 0x460f2538 : 0x540a1826;
            theme::grad_box(g, 0, 0, w, h, 13.f, t, b_col, 1.0f, focus ? 0xb0f5c982 : 0x52e6eff7);
            theme::label(g, text, 0.f, 0.f, w, h, 15.f, theme::white, true, StringAlignmentCenter);
        }
        return;
    }

    const ARGB fill = pressed ? 0x4ae6eff7 : hover ? 0x36e6eff7 : 0x22e6eff7;
    theme::box(g, 0, 0, w, h, 13.f, fill);
    theme::box(g, 0.5f, 0.5f, w - 1.f, h - 1.f, 13.f, focus ? 0xb0f5c982 : 0x52e6eff7, 1.0f);
    theme::label(g, text, 0.f, 0.f, w, h, 15.f, theme::white, true, StringAlignmentCenter);
}

void Panel::paint(Graphics& g) const {
    auto title = [&](const std::wstring& text, int y) {
        theme::label(g, text, float(left), float(y), float(form_width), 44.f, 28.f, theme::white, true);
    };
    auto message = [&](const std::wstring& text, int y) {
        theme::label(g, text, float(left), float(y), float(form_width), 24.f, 14.f, theme::muted);
    };
    auto field_pair = [&](const std::wstring& key1, const std::wstring& val1,
                          const std::wstring& key2, const std::wstring& val2) {
        theme::box(g, float(left), float(fields_y), float(form_width), float(row * 2), 18.f, theme::field_fill);
        theme::box(g, float(left) + 0.5f, float(fields_y) + 0.5f,
                   float(form_width) - 1.f, float(row * 2) - 1.f, 18.f, theme::field_rim, 1.0f);
        Pen sep(theme::field_sep, 1.0f);
        g.DrawLine(&sep, left + 14, password_y, edge - 14, password_y);

        theme::label(g, key1, float(left + 15), float(id_y + 10), float(form_width - 78), 18.f,
                     12.f, theme::label_mist);
        theme::label(g, val1, float(left + 15), float(id_y + 29), float(form_width - 78), 34.f,
                     24.f, theme::white, true, StringAlignmentNear, L"Segoe UI");

        theme::label(g, key2, float(left + 15), float(password_y + 10), float(form_width - 78), 18.f,
                     12.f, theme::label_mist);
        theme::label(g, val2, float(left + 15), float(password_y + 29), float(form_width - 78), 34.f,
                     24.f, theme::white, true, StringAlignmentNear, L"Segoe UI");
    };
    auto single_field = [&](const std::wstring& key, const std::wstring& val) {
        theme::box(g, float(left), float(fields_y - 2), float(form_width), 74.f, 18.f, theme::field_fill);
        theme::box(g, float(left) + 0.5f, float(fields_y - 1.5f),
                   float(form_width) - 1.f, 73.f, 18.f, theme::field_rim, 1.0f);
        theme::label(g, key, float(left + 15), float(fields_y + 8), float(form_width - 30), 18.f,
                     12.f, theme::label_mist);
        theme::label(g, val, float(left + 15), float(fields_y + 28), float(form_width - 30), 34.f,
                     24.f, theme::white, true, StringAlignmentNear, L"Segoe UI");
    };

    switch (view.phase) {
    case Phase::waiting: pill(g, left, 86, L"已就绪", theme::sky, theme::sky_text, theme::sky_bg, theme::sky_rim); break;
    case Phase::request: pill(g, left, 86, L"新请求", theme::sun, theme::sun_text, theme::sun_bg, theme::sun_rim); break;
    case Phase::active: {
        const bool relay = view.route == L"中继";
        const bool p2p = view.route == L"P2P";
        std::wstring text = view.route.empty() ? L"已连接" : view.route;
        if (active_seconds >= 0) text += L" · " + format_elapsed(active_seconds);
        pill(g, left, 86, text,
             relay ? theme::terracotta : (p2p ? theme::azure : theme::sky),
             relay ? theme::terracotta_text : (p2p ? theme::azure_text : theme::sky_text),
             relay ? theme::terracotta_bg : (p2p ? theme::azure_bg : theme::sky_bg),
             relay ? theme::terracotta_rim : (p2p ? theme::azure_rim : theme::sky_rim));
        break;
    }
    case Phase::starting: pill(g, left, 86, L"连接中", theme::sky, theme::sky_text, theme::sky_bg, theme::sky_rim); break;
    case Phase::stopping: pill(g, left, 86, L"断开中", theme::idle_dot, theme::idle_text, theme::idle_bg, theme::idle_rim); break;
    case Phase::error: pill(g, left, 86, L"连接失败", theme::coral, theme::coral_text, theme::coral_bg, theme::coral_rim); break;
    case Phase::idle:
        pill(g, left, 86, view.server_id.empty() ? L"未配置" : L"已暂停",
             theme::idle_dot, theme::idle_text, theme::idle_bg, theme::idle_rim);
        break;
    }

    switch (view.phase) {
    case Phase::waiting: {
        title(L"等待平板连接", 122);
        const auto key = feedback == Feedback::copied ? L"本机 ID  ·  已复制" :
                         feedback == Feedback::failed ? L"本机 ID  ·  复制失败" : L"本机 ID";
        field_pair(key, grouped(view.id), L"访问密码", visible ? view.password : L"• • • • • •");
        break;
    }
    case Phase::request:
        title(view.trustable ? L"信任这台平板？" : L"允许这次连接？", 122);
        single_field(L"请求设备 ID", grouped(view.remote));
        message(view.trustable ? L"同意后下次可免确认连接" : L"允许后可查看并控制此电脑", 264);
        break;
    case Phase::active: {
        title(L"远程控制中", 122);
        single_field(L"已连接的设备", grouped(view.remote));
        const auto delay = view.rtt < 0 ? L"—" : std::to_wstring(view.rtt) + L" ms";
        const auto rate = view.fps < 1 ? L"—" : std::to_wstring(view.fps) + L" FPS";
        const ARGB route_color = view.route == L"中继" ? theme::terracotta
                               : view.route == L"P2P" ? theme::azure
                               : (view.route == L"局域网" || view.route == L"直连") ? theme::sky
                               : theme::white;
        const ARGB delay_color = view.rtt < 0 ? theme::white
                               : (view.rtt < 30 ? theme::sky : (view.rtt < 80 ? theme::sun : theme::coral));
        auto stat = [&](int x, const wchar_t* name, const std::wstring& value, ARGB value_color) {
            theme::box(g, float(x), 268.f, 104.f, 70.f, 12.f, theme::stat_fill);
            theme::box(g, float(x) + 0.5f, 268.5f, 103.f, 69.f, 12.f, theme::stat_rim, 1.0f);
            theme::label(g, name, float(x + 10), 276.f, 84.f, 18.f, 12.f, theme::label_mist);
            theme::label(g, value, float(x + 10), 296.f, 84.f, 32.f, 16.f, value_color, true);
        };
        stat(left, L"连接方式", view.route.empty() ? L"—" : view.route, route_color);
        stat(left + 112, L"往返延迟", delay, delay_color);
        stat(left + 224, L"目标帧率", rate, theme::white);
        break;
    }
    default: {
        auto state = g.Save();
        g.TranslateTransform(float(left), 122.f);
        devices(g);
        g.Restore(state);
        if (view.phase == Phase::idle) {
            if (view.server_id.empty()) {
                title(L"配置信令服务器", 172);
                message(L"首次使用请先填写服务器地址与端口", 222);
            } else {
                title(L"远程访问", 172);
                message(L"开启后在平板输入本机 ID 与密码即可连接", 222);
            }
            if (!view.message.empty()) message(view.message, 254);
        } else {
            const auto text = view.phase == Phase::error ? L"连接失败" :
                              view.phase == Phase::starting ? L"正在连接服务器…" : L"正在断开连接…";
            title(text, 172);
            if (!view.message.empty()) {
                Font font(L"Microsoft YaHei UI", 14, FontStyleRegular, UnitPixel);
                SolidBrush drop(theme::shadow_ink);
                g.DrawString(view.message.c_str(), -1, &font,
                             RectF(float(left), 224.f, float(form_width), 92.f), nullptr, &drop);
                SolidBrush brush(theme::muted);
                g.DrawString(view.message.c_str(), -1, &font,
                             RectF(float(left), 223.f, float(form_width), 92.f), nullptr, &brush);
            }
        }
    }
    }
}
} // namespace sailframe::ui
