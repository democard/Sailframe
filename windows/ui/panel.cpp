#include "panel.h"
#include "theme.h"
#include <algorithm>
#include <cmath>

namespace sailframe::ui {
using namespace Gdiplus;
namespace {
constexpr int row = 66, edge = left + form_width;
constexpr int fields_y = 186, id_y = fields_y, password_y = fields_y + row, button_h = 46;
constexpr int icon_size = 38, icon_x = edge - icon_size - 4;
constexpr float lunar_x = float(card_x) + (float(card_w) - 154.f) / 2.f;
constexpr float lunar_y = float(card_y) + 14.f;
constexpr float lunar_w = 154.f, lunar_h = 74.f;
constexpr float pi = 3.14159265358979323846f;

std::wstring grouped(const std::wstring& id) {
    return id.size() == 9 ? id.substr(0, 3) + L" " + id.substr(3, 3) + L" " + id.substr(6) : id;
}

std::wstring server_short(const View& v) {
    if (!v.server_name.empty()) return v.server_name;
    if (!v.server.empty()) return v.server;
    return L"未配置";
}

void draw_sparkle(Graphics& g, float cx, float cy, float rx, float ry, ARGB color) {
    GraphicsPath p;
    theme::add_quad_bezier(p, cx, cy - ry, cx + rx * 0.16f, cy - ry * 0.12f, cx + rx, cy);
    theme::add_quad_bezier(p, cx + rx, cy, cx + rx * 0.16f, cy + ry * 0.12f, cx, cy + ry);
    theme::add_quad_bezier(p, cx, cy + ry, cx - rx * 0.16f, cy + ry * 0.12f, cx - rx, cy);
    theme::add_quad_bezier(p, cx - rx, cy, cx - rx * 0.16f, cy - ry * 0.12f, cx, cy - ry);
    p.CloseFigure();
    SolidBrush fill(color);
    g.FillPath(&fill, &p);
}

void devices(Graphics& g) {
    Pen pen(theme::muted, 2.0f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    theme::box(g, 2, 1, 52, 34, 5, theme::muted, 2.0f);
    g.DrawLine(&pen, 28, 35, 28, 42);
    g.DrawLine(&pen, 18, 42, 38, 42);
    theme::box(g, 72, 6, 28, 37, 5, theme::muted, 2.0f);
    g.DrawLine(&pen, 83, 38, 89, 38);
    SolidBrush dot(theme::accent);
    for (int i = 0; i < 4; ++i) g.FillEllipse(&dot, 41 + i * 8, 17, 3, 3);
}

void brand_mark(Graphics& g, float x, float y) {
    auto state = g.Save();
    g.TranslateTransform(x, y);
    g.ScaleTransform(0.72f, 0.72f);
    SolidBrush moon(0xfff9cc7b);
    g.FillEllipse(&moon, 7.5f, 7.5f, 9.0f, 9.0f);
    SolidBrush sail(0xffeed4ac);
    PointF main_sail[] = {{9.f, 29.f}, {35.f, 4.f}, {25.f, 29.f}, {9.f, 32.f}};
    g.FillPolygon(&sail, main_sail, 4);
    PointF jib[] = {{29.f, 28.f}, {36.f, 8.f}, {40.f, 23.f}, {29.f, 28.f}};
    g.FillPolygon(&sail, jib, 4);
    GraphicsPath hull;
    hull.AddBezier(4.f, 35.f, 13.f, 34.f, 20.f, 37.f, 28.f, 34.f);
    hull.AddBezier(28.f, 34.f, 34.f, 32.f, 40.f, 29.f, 45.f, 27.f);
    hull.AddBezier(45.f, 27.f, 41.f, 37.f, 35.f, 42.f, 23.f, 42.f);
    hull.AddBezier(23.f, 42.f, 15.f, 42.f, 9.f, 40.f, 4.f, 35.f);
    hull.CloseFigure();
    g.FillPath(&sail, &hull);
    g.Restore(state);

    Font face(L"Georgia", 24.f, FontStyleItalic, UnitPixel);
    StringFormat format(StringFormatFlagsNoWrap);
    format.SetLineAlignment(StringAlignmentCenter);
    SolidBrush drop(theme::shadow_ink);
    g.DrawString(L"Sailframe", 9, &face, RectF{x + 41.f, y - 3.f, 180.f, 40.f}, &format, &drop);
    SolidBrush ink(0xfffff0d8);
    g.DrawString(L"Sailframe", 9, &face, RectF{x + 41.f, y - 4.f, 180.f, 40.f}, &format, &ink);
}

void draw_status_badge(Graphics& g, float cx, float y, const std::wstring& text,
                       ARGB dot_color, ARGB fg, ARGB bg = 0, ARGB rim = 0) {
    Font face(L"Microsoft YaHei UI", 12.f, FontStyleRegular, UnitPixel);
    StringFormat format(StringFormatFlagsNoWrap);
    RectF measured{};
    g.MeasureString(text.c_str(), int(text.size()), &face, PointF{0.f, 0.f}, &format, &measured);
    const bool boxed = bg != 0;
    const float h = 22.f;
    const float content_w = 14.f + measured.Width;
    const float w = boxed ? std::min(float(form_width), content_w + 20.f) : content_w;
    const float x = cx - w / 2.f;
    if (boxed) {
        theme::box(g, x, y, w, h, h / 2.f, bg);
        if (rim != 0) theme::box(g, x + 0.5f, y + 0.5f, w - 1.f, h - 1.f, h / 2.f - 0.5f, rim, 1.0f);
    }
    const float dot_x = boxed ? x + 9.f : x;
    SolidBrush halo((dot_color & 0x00ffffffu) | 0x55000000u);
    g.FillEllipse(&halo, dot_x - 2.f, y + (h - 10.f) / 2.f, 10.f, 10.f);
    SolidBrush dot(dot_color);
    g.FillEllipse(&dot, dot_x, y + (h - 6.f) / 2.f, 6.f, 6.f);
    SolidBrush brush(fg);
    format.SetLineAlignment(StringAlignmentCenter);
    const float text_x = dot_x + 12.f;
    g.DrawString(text.c_str(), int(text.size()), &face,
                 RectF{text_x, y, std::max(10.f, w - (text_x - x) - (boxed ? 8.f : 0.f)), h},
                 &format, &brush);
}

void draw_hairline(Graphics& g, float x1, float x2, float y) {
    LinearGradientBrush line(PointF{x1, y}, PointF{x2, y}, Color(0x00cfc4dc), Color(0x00cfc4dc));
    Color cols[] = {Color(0x00cfc4dc), Color(0x3ecfc4dc), Color(0x4ac5bad0), Color(0x3ecfc4dc), Color(0x00cfc4dc)};
    REAL pos[] = {0.0f, 0.14f, 0.5f, 0.86f, 1.0f};
    line.SetInterpolationColors(cols, pos, 5);
    Pen pen(&line, 1.0f);
    g.DrawLine(&pen, x1, y, x2, y);
}

void eye(Graphics& g, bool visible, ARGB color) {
    Pen pen(color, 1.65f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawBezier(&pen, 9, 19, 13, 11, 25, 11, 29, 19);
    g.DrawBezier(&pen, 9, 19, 13, 27, 25, 27, 29, 19);
    g.DrawEllipse(&pen, 16, 16, 6, 6);
    if (visible) g.DrawLine(&pen, 11, 11, 27, 27);
}

void copy_icon(Graphics& g, Feedback feedback, ARGB color) {
    Pen pen(feedback == Feedback::copied ? theme::accent : color, 1.65f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    if (feedback == Feedback::copied) {
        g.DrawLine(&pen, 12, 19, 17, 24);
        g.DrawLine(&pen, 17, 24, 26, 14);
    } else {
        g.DrawArc(&pen, 11, 10, 5, 5, 180, 90);
        g.DrawLine(&pen, 11, 13, 11, 22);
        g.DrawLine(&pen, 14, 10, 23, 10);
        theme::box(g, 15, 14, 12, 14, 2.5f, color, 1.65f);
    }
}

void draw_lunar_crest(Graphics& g) {
    auto sx = [](float u) { return lunar_x + u * (lunar_w / 280.f); };
    auto sy = [](float v) { return lunar_y + v * (lunar_h / 134.f); };
    const float sc = lunar_w / 280.f;

    {
        GraphicsPath halo;
        halo.AddEllipse(sx(75.f), sy(2.f), 130.f * sc, 130.f * (lunar_h / 134.f));
        PathGradientBrush brush(&halo);
        brush.SetCenterColor(Color(0x66ffd59b));
        Color edge_col(0x00e39770);
        int one = 1;
        brush.SetSurroundColors(&edge_col, &one);
        g.FillEllipse(&brush, sx(75.f), sy(2.f), 130.f * sc, 130.f * (lunar_h / 134.f));
    }

    auto state = g.Save();
    g.TranslateTransform(lunar_x, lunar_y);
    g.ScaleTransform(lunar_w / 280.f, lunar_h / 134.f);

    {
        auto s1 = g.Save();
        g.TranslateTransform(140.f, 68.f);
        g.RotateTransform(-10.f);
        Pen orbit1(0xd6f3c894, 0.85f);
        g.DrawEllipse(&orbit1, -107.f, -22.f, 214.f, 44.f);
        g.Restore(s1);

        auto s2 = g.Save();
        g.TranslateTransform(140.f, 68.f);
        g.RotateTransform(12.f);
        Pen orbit2(0x6bf3c894, 0.8f);
        g.DrawEllipse(&orbit2, -92.f, -20.f, 184.f, 40.f);
        g.Restore(s2);

        Pen ring(0x98f3c894, 0.8f);
        REAL dash[] = {1.5f, 4.8f};
        ring.SetDashPattern(dash, 2);
        g.DrawEllipse(&ring, 100.f, 26.f, 80.f, 80.f);

        Pen rays(0xabf3c894, 0.8f);
        g.DrawLine(&rays, 140.f, 0.f, 140.f, 25.f);
        g.DrawLine(&rays, 140.f, 109.f, 140.f, 128.f);
        g.DrawLine(&rays, 37.f, 86.f, 6.f, 92.f);
        g.DrawLine(&rays, 244.f, 50.f, 273.f, 45.f);
    }

    {
        SolidBrush dark_disc(0xff412e49);
        g.FillEllipse(&dark_disc, 111.f, 37.f, 58.f, 58.f);
        Pen rim(0xfff6cd91, 0.8f);
        g.DrawEllipse(&rim, 111.f, 37.f, 58.f, 58.f);

        GraphicsPath crescent;
        crescent.AddArc(111.f, 37.f, 58.f, 58.f, 270.f, -270.f);
        crescent.AddBezier(169.f, 66.f, 151.f, 81.f, 119.f, 58.f, 140.f, 37.f);
        crescent.CloseFigure();
        LinearGradientBrush moon_grad(PointF{111.f, 37.f}, PointF{150.f, 95.f},
                                      Color(0xffffefd2), Color(0xffc88670));
        Color mcols[] = {Color(0xffffefd2), Color(0xfff4c388), Color(0xffc88670)};
        REAL mpos[] = {0.0f, 0.62f, 1.0f};
        moon_grad.SetInterpolationColors(mcols, mpos, 3);
        g.FillPath(&moon_grad, &crescent);
    }

    draw_sparkle(g, 149.f, 54.f, 4.1f, 7.5f, 0xffffdfab);
    draw_sparkle(g, 140.f, 16.f, 3.8f, 6.9f, 0xffffdfab);
    draw_sparkle(g, 140.f, 120.f, 2.9f, 5.3f, 0xffffdfab);
    draw_sparkle(g, 50.f, 56.f, 3.9f, 7.0f, 0xffffdfab);
    draw_sparkle(g, 230.f, 81.f, 4.0f, 7.2f, 0xffffdfab);

    SolidBrush star(0xffffdfab);
    g.FillEllipse(&star, 74.2f, 92.2f, 3.5f, 3.5f);
    g.FillEllipse(&star, 198.7f, 38.7f, 2.5f, 2.5f);
    g.FillEllipse(&star, 115.f, 13.f, 2.1f, 2.1f);
    g.FillEllipse(&star, 95.f, 40.f, 2.0f, 2.0f);
    g.FillEllipse(&star, 165.8f, 111.8f, 2.4f, 2.4f);

    g.Restore(state);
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

void Panel::build_portal_clip(GraphicsPath& path) const {
    theme::add_portal_arch(path, float(card_x), float(card_y), float(card_w), float(card_h));
}

RECT Panel::bounds(Control control) const {
    const int trust_w = 168;
    const int trust_x = card_x + (card_w - trust_w) / 2;
    switch (control) {
    case copy_id: return {icon_x, id_y + 14, icon_x + icon_size, id_y + 14 + icon_size};
    case reveal: return {icon_x, password_y + 14, icon_x + icon_size, password_y + 14 + icon_size};
    case server_select:
        if (view.phase == Phase::waiting) return {left, 336, edge, 382};
        if (view.phase == Phase::active) return {left, 338, edge, 382};
        if (view.phase == Phase::request) return {left, 360, edge, 404};
        return {left, 332, edge, 376};
    case decline: return {edge - 104, 298, edge, 298 + button_h};
    case primary:
        if (view.phase == Phase::request) return {left, 298, edge - 114, 298 + button_h};
        if (view.phase == Phase::active) return {left, 396, edge, 396 + button_h};
        return {left, 388, edge, 388 + button_h};
    case clear_trust:
        if (view.phase == Phase::waiting) return {trust_x, 398, trust_x + trust_w, 432};
        return {trust_x, 444, trust_x + trust_w, 478};
    }
    return {};
}

const wchar_t* Panel::caption(Control control) const {
    switch (control) {
    case copy_id: return view.phase == Phase::waiting ? L"复制本机 ID" : nullptr;
    case reveal: return view.phase == Phase::waiting ? (visible ? L"隐藏密码" : L"显示密码") : nullptr;
    case decline: return view.phase == Phase::request ? L"拒绝" : nullptr;
    case clear_trust:
        if (view.phase != Phase::idle && view.phase != Phase::waiting && view.phase != Phase::error)
            return nullptr;
        if (feedback == Feedback::trust_cleared) return L"可信设备已清除";
        if (feedback == Feedback::trust_failed) return L"清除失败，请重试";
        return L"清除可信设备";
    case server_select: return L"切换服务器";
    case primary:
        switch (view.phase) {
        case Phase::idle: return L"允许连接";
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
    auto sx = [&](float u) { return float(card_x) + u * (float(card_w) / 460.f); };
    auto sy = [&](float v) { return float(card_y) + v * (float(card_h) / 620.f); };

    GraphicsPath portal_path;
    build_portal_clip(portal_path);

    {
        auto s = g.Save();
        g.TranslateTransform(0.f, 8.f);
        Pen shadow1(0x1cc38d94, 8.f);
        g.DrawPath(&shadow1, &portal_path);
        Pen shadow2(0x28120e24, 4.f);
        g.DrawPath(&shadow2, &portal_path);
        g.Restore(s);
    }

    {
        GraphicsPath echo1;
        echo1.AddLine(sx(-1.f), sy(343.f), sx(-1.f), sy(219.f));
        echo1.AddBezier(sx(-1.f), sy(219.f), sx(-1.f), sy(89.f), sx(100.f), sy(2.f), sx(230.f), sy(2.f));
        echo1.AddBezier(sx(230.f), sy(2.f), sx(360.f), sy(2.f), sx(461.f), sy(94.f), sx(461.f), sy(221.f));
        echo1.AddLine(sx(461.f), sy(221.f), sx(461.f), sy(300.f));
        LinearGradientBrush echo_grad(PointF{sx(-1.f), sy(2.f)}, PointF{sx(110.f), sy(343.f)},
                                      Color(0xb5f4bb77), Color(0x6cd8a7ae));
        Pen echo_pen(&echo_grad, 0.9f);
        g.DrawPath(&echo_pen, &echo1);

        GraphicsPath echo_left;
        echo_left.AddBezier(sx(-12.f), sy(238.f), sx(-15.f), sy(111.f), sx(74.f), sy(5.f), sx(209.f), sy(-7.f));
        Pen rose_pen(0x4ac38d94, 0.9f);
        g.DrawPath(&rose_pen, &echo_left);

        GraphicsPath echo_right;
        theme::add_quad_bezier(echo_right, sx(471.f), sy(237.f), sx(474.f), sy(135.f), sx(406.f), sy(68.f));
        g.DrawPath(&rose_pen, &echo_right);
    }

    {
        LinearGradientBrush amethyst(PointF{float(card_x), float(card_y)},
                                     PointF{float(card_x) + float(card_w) * 0.34f, float(card_y + card_h)},
                                     Color(0x5c302343), Color(0xf2201f3e));
        Color acols[] = {Color(0x5c302343), Color(0xcc302543), Color(0xf2201f3e)};
        REAL apos[] = {0.0f, 0.54f, 1.0f};
        amethyst.SetInterpolationColors(acols, apos, 3);
        g.FillPath(&amethyst, &portal_path);
    }

    {
        auto st = g.Save();
        g.SetClip(&portal_path);
        GraphicsPath dome;
        dome.AddEllipse(sx(-40.f), sy(-10.f), sx(540.f) - sx(0.f), sy(430.f) - sy(-10.f));
        PathGradientBrush dome_brush(&dome);
        dome_brush.SetCenterColor(Color(0x30db957c));
        Color dome_edge(0x00c38d94);
        int one = 1;
        dome_brush.SetSurroundColors(&dome_edge, &one);
        g.FillRectangle(&dome_brush, sx(9.f), sy(13.f), sx(442.f) - sx(0.f), sy(400.f) - sy(0.f));
        g.Restore(st);
    }

    {
        LinearGradientBrush rim(PointF{float(card_x), float(card_y)},
                                PointF{float(card_x) + float(card_w) * 0.25f, float(card_y + card_h)},
                                Color(0xfff4bb77), Color(0x99efd1a7));
        Color cols[] = {Color(0xfff4bb77), Color(0x80f7bc8e), Color(0x5cd8a7ae), Color(0x99efd1a7)};
        REAL pos[] = {0.0f, 0.34f, 0.78f, 1.0f};
        rim.SetInterpolationColors(cols, pos, 4);
        Pen pen(&rim, 1.25f);
        g.DrawPath(&pen, &portal_path);
    }

    {
        GraphicsPath inner;
        inner.AddBezier(sx(22.f), sy(248.f), sx(21.f), sy(118.f), sx(112.f), sy(24.f), sx(230.f), sy(24.f));
        inner.AddBezier(sx(230.f), sy(24.f), sx(349.f), sy(24.f), sx(437.f), sy(116.f), sx(438.f), sy(240.f));
        Pen dash_pen(0x80ffcf93, 1.0f);
        REAL pat[] = {1.2f, 6.8f};
        dash_pen.SetDashPattern(pat, 2);
        g.DrawPath(&dash_pen, &inner);
    }

    draw_sparkle(g, sx(8.f), sy(283.f), 5.f, 18.f, 0xffffce9b);
    draw_sparkle(g, sx(451.f), sy(360.f), 5.f, 15.f, 0xffffce9b);
    SolidBrush glint(0xffffce9b);
    g.FillEllipse(&glint, sx(9.f) - 1.5f, sy(321.f) - 1.5f, 3.0f, 3.0f);
    g.FillEllipse(&glint, sx(451.f) - 1.5f, sy(328.f) - 1.5f, 3.0f, 3.0f);

    {
        GraphicsPath wave;
        wave.AddBezier(sx(65.f), sy(587.f), sx(158.f), sy(568.f), sx(165.f), sy(613.f), sx(218.f), sy(613.f));
        wave.AddBezier(sx(218.f), sy(613.f), sx(291.f), sy(613.f), sx(291.f), sy(559.f), sx(397.f), sy(593.f));
        LinearGradientBrush wave_grad(PointF{sx(65.f), sy(560.f)}, PointF{sx(397.f), sy(613.f)},
                                      Color(0xaef4bb77), Color(0x99efd1a7));
        Pen wave_pen(&wave_grad, 1.0f);
        g.DrawPath(&wave_pen, &wave);
    }

    draw_lunar_crest(g);
    brand_mark(g, 34.f, 26.f);
}

void Panel::button(Graphics& g, Control control, bool hover, bool pressed, bool focus) const {
    auto b = bounds(control);
    const float w = float(b.right - b.left), h = float(b.bottom - b.top);
    if (control == copy_id || control == reveal) {
        if (pressed) theme::box(g, 2.f, 2.f, w - 4.f, h - 4.f, (h - 4.f) / 2.f, 0x2addd4ee);
        else if (hover) theme::box(g, 2.f, 2.f, w - 4.f, h - 4.f, (h - 4.f) / 2.f, 0x1addd4ee);
        if (focus) theme::box(g, 2.f, 2.f, w - 4.f, h - 4.f, (h - 4.f) / 2.f, 0x70d4a574, 1.0f);
        const ARGB icon_col = (hover || pressed) ? 0xfff8f4f1 : 0xffe8e2df;
        if (control == copy_id) copy_icon(g, feedback, icon_col);
        else eye(g, visible, icon_col);
        return;
    }

    if (control == server_select) {
        const ARGB fill = pressed ? 0x5e82769d : hover ? 0x4b82769d : 0x32645879;
        const ARGB rim_col = (hover || pressed) ? 0x78e4dfe0 : focus ? 0x90d4a574 : 0x4dd9cfd2;
        const ARGB lbl_col = (hover || pressed) ? 0xfff6f2ef : 0xffe3dce0;
        const float r = h / 2.f;
        theme::box(g, 0.f, 0.f, w, h, r, fill);
        theme::box(g, 0.5f, 0.5f, w - 1.f, h - 1.f, r - 0.5f, rim_col, 1.0f);
        Pen sicon(lbl_col, 1.4f);
        for (int row_y : {15, 23}) {
            theme::box(g, 18.f, float(row_y), 16.f, 6.f, 1.5f, lbl_col, 1.4f);
            g.DrawLine(&sicon, 21, row_y + 3, 23, row_y + 3);
        }
        theme::label(g, L"当前服务器", 42.f, 0.f, 84.f, h, 13.f, lbl_col, false,
                     StringAlignmentNear, L"Microsoft YaHei UI", false);
        theme::label(g, server_short(view), 126.f, 0.f, w - 160.f, h, 13.f, theme::paper, true,
                     StringAlignmentFar, L"Microsoft YaHei UI", false);
        Pen chev(0xffdfd9dd, 1.6f);
        chev.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        const float cx = w - 26.f, cy = h / 2.f - 2.f;
        g.DrawLine(&chev, cx, cy, cx + 4.f, cy + 4.f);
        g.DrawLine(&chev, cx + 4.f, cy + 4.f, cx + 8.f, cy);
        return;
    }

    if (control == clear_trust) {
        theme::shield_icon(g, 20, 10);
        if (const auto* text = caption(control)) {
            const ARGB color = feedback == Feedback::trust_cleared ? theme::accent
                             : feedback == Feedback::trust_failed ? theme::coral
                             : (hover || pressed || focus) ? 0xffffe6bb : theme::muted;
            theme::label(g, text, 40.f, 0.f, w - 48.f, h, 12.5f, color, false,
                         StringAlignmentNear, L"Microsoft YaHei UI", false);
            if (hover || pressed || focus) {
                Font face(L"Microsoft YaHei UI", 12.5f, FontStyleRegular, UnitPixel);
                StringFormat format(StringFormatFlagsNoWrap);
                RectF measured{};
                g.MeasureString(text, -1, &face, PointF{0.f, 0.f}, &format, &measured);
                const float line_end = std::min(w - 8.f, 40.f + measured.Width);
                Pen ul(color, 1.0f);
                g.DrawLine(&ul, 40.f, h - 7.f, line_end, h - 7.f);
            }
        }
        return;
    }

    const auto* text = caption(control);
    if (!text) return;
    const float r = h / 2.f;

    if (control == primary) {
        if (view.phase == Phase::active) {
            const ARGB fill = pressed ? theme::danger_press : hover ? theme::danger_hover : theme::danger_fill;
            theme::box(g, 0, 0, w, h, r, fill);
            theme::box(g, 0.5f, 0.5f, w - 1.f, h - 1.f, r - 0.5f,
                       focus ? 0xccffffff : theme::danger_rim, 1.0f);
            theme::label(g, text, 0.f, 0.f, w, h, 14.5f, 0xfff4ced5, true,
                         StringAlignmentCenter, L"Microsoft YaHei UI", false);
        } else if (view.phase == Phase::idle || view.phase == Phase::request || view.phase == Phase::error) {
            const ARGB t = pressed ? 0xffc6945f : hover ? 0xfff4d0a9 : theme::gold_top;
            const ARGB b_col = pressed ? 0xffb8834d : hover ? 0xffe4b882 : theme::gold_bot;
            theme::grad_box(g, 0, 0, w, h, r, t, b_col, 1.0f, theme::gold_rim);
            if (focus) theme::box(g, 3.f, 3.f, w - 6.f, h - 6.f, r - 3.f, 0x701a1a3e, 1.0f);
            theme::label(g, text, 0.f, 0.f, w, h, 14.5f, theme::gold_ink, true,
                         StringAlignmentCenter, L"Microsoft YaHei UI", false);
        } else {
            const ARGB fill = pressed ? 0x48c38d94 : hover ? 0x30c38d94 : 0x22645879;
            theme::box(g, 0, 0, w, h, r, fill);
            theme::box(g, 0.5f, 0.5f, w - 1.f, h - 1.f, r - 0.5f,
                       focus ? 0xb0d4a574 : 0x55d4a574, 1.0f);
            theme::label(g, text, 0.f, 0.f, w, h, 14.5f, theme::paper, true,
                         StringAlignmentCenter, L"Microsoft YaHei UI", false);
        }
        return;
    }

    const ARGB fill = pressed ? 0x48c38d94 : hover ? 0x30c38d94 : 0x22645879;
    theme::box(g, 0, 0, w, h, r, fill);
    theme::box(g, 0.5f, 0.5f, w - 1.f, h - 1.f, r - 0.5f,
               focus ? 0xb0d4a574 : 0x55d4a574, 1.0f);
    theme::label(g, text, 0.f, 0.f, w, h, 14.5f, theme::paper, true,
                 StringAlignmentCenter, L"Microsoft YaHei UI", false);
}

void Panel::paint(Graphics& g) const {
    {
        auto st = g.Save();
        g.TranslateTransform(lunar_x, lunar_y);
        g.ScaleTransform(lunar_w / 280.f, lunar_h / 134.f);
        const float theta = float(orbit_phase * 2.0 * pi);
        const float lx = 107.f * std::cos(theta);
        const float ly = 22.f * std::sin(theta);
        const float rad = -10.f * pi / 180.f;
        const float px = 140.f + lx * std::cos(rad) - ly * std::sin(rad);
        const float py = 68.f + lx * std::sin(rad) + ly * std::cos(rad);
        SolidBrush planet(0xffe5a776);
        g.FillEllipse(&planet, px - 3.8f, py - 3.8f, 7.6f, 7.6f);
        g.Restore(st);
    }

    const float center_x = float(card_x) + float(card_w) / 2.f;
    auto title = [&](const std::wstring& text, int y) {
        theme::label(g, text, float(left), float(y), float(form_width), 36.f, 25.f,
                     theme::white, false, StringAlignmentCenter, L"Microsoft YaHei UI");
    };
    auto message = [&](const std::wstring& text, int y) {
        theme::label(g, text, float(left), float(y), float(form_width), 24.f, 13.5f,
                     theme::muted, false, StringAlignmentCenter, L"Microsoft YaHei UI");
    };
    auto field_pair = [&](const std::wstring& key1, const std::wstring& val1,
                          const std::wstring& key2, const std::wstring& val2) {
        draw_hairline(g, float(left), float(edge), float(fields_y));
        draw_hairline(g, float(left), float(edge), float(password_y));
        draw_hairline(g, float(left), float(edge), float(password_y + row));

        theme::label(g, key1, float(left + 4), float(id_y + 10), float(form_width - 52), 18.f,
                     12.5f, theme::muted, false, StringAlignmentNear, L"Microsoft YaHei UI", false);
        theme::label(g, val1, float(left + 4), float(id_y + 27), float(form_width - 52), 34.f,
                     27.f, theme::value_gold, false, StringAlignmentNear, L"Georgia", false);

        theme::label(g, key2, float(left + 4), float(password_y + 10), float(form_width - 52), 18.f,
                     12.5f, theme::muted, false, StringAlignmentNear, L"Microsoft YaHei UI", false);
        theme::label(g, val2, float(left + 4), float(password_y + 27), float(form_width - 52), 34.f,
                     21.f, theme::value_gold, false, StringAlignmentNear, L"Georgia", false);
    };
    auto single_field = [&](const std::wstring& key, const std::wstring& val) {
        draw_hairline(g, float(left), float(edge), float(fields_y));
        draw_hairline(g, float(left), float(edge), float(fields_y + row));
        theme::label(g, key, float(left + 4), float(fields_y + 10), float(form_width - 8), 18.f,
                     12.5f, theme::muted, false, StringAlignmentNear, L"Microsoft YaHei UI", false);
        theme::label(g, val, float(left + 4), float(fields_y + 27), float(form_width - 8), 34.f,
                     25.f, theme::value_gold, false, StringAlignmentNear, L"Georgia", false);
    };

    switch (view.phase) {
    case Phase::waiting: draw_status_badge(g, center_x, 114.f, L"已就绪", theme::ready_dot, 0xffe5d8c9); break;
    case Phase::request: draw_status_badge(g, center_x, 114.f, L"新请求", theme::sun, theme::sun_text); break;
    case Phase::active: {
        const bool relay = view.route == L"中继";
        const bool p2p = view.route == L"P2P";
        std::wstring text = view.route.empty() ? L"已连接" : view.route;
        if (active_seconds >= 0) text += L" · " + format_elapsed(active_seconds);
        draw_status_badge(g, center_x, 114.f, text,
                          relay ? theme::terracotta : (p2p ? theme::azure : theme::sky),
                          relay ? theme::terracotta_text : (p2p ? theme::azure_text : theme::sky_text),
                          relay ? theme::terracotta_bg : (p2p ? theme::azure_bg : theme::sky_bg),
                          relay ? theme::terracotta_rim : (p2p ? theme::azure_rim : theme::sky_rim));
        break;
    }
    case Phase::starting: draw_status_badge(g, center_x, 114.f, L"连接中", theme::sky, theme::sky_text); break;
    case Phase::stopping: draw_status_badge(g, center_x, 114.f, L"断开中", theme::idle_dot, theme::idle_text); break;
    case Phase::error: draw_status_badge(g, center_x, 114.f, L"连接失败", theme::coral, theme::coral_text); break;
    case Phase::idle: draw_status_badge(g, center_x, 114.f, L"已暂停", theme::idle_dot, theme::idle_text); break;
    }

    switch (view.phase) {
    case Phase::waiting: {
        title(L"等待设备连接", 140);
        const auto key = feedback == Feedback::copied ? L"本机 ID  ·  已复制" :
                         feedback == Feedback::failed ? L"本机 ID  ·  复制失败" : L"本机 ID";
        field_pair(key, grouped(view.id), L"访问密码", visible ? view.password : L"• • • • • •");
        break;
    }
    case Phase::request:
        title(view.trustable ? L"信任这台设备？" : L"允许这次连接？", 140);
        single_field(L"请求设备 ID", grouped(view.remote));
        message(view.trustable ? L"同意后下次可免确认连接" : L"允许后可查看并控制此电脑", 260);
        break;
    case Phase::active: {
        title(L"远程控制中", 140);
        single_field(L"已连接的设备", grouped(view.remote));
        const auto delay = view.rtt < 0 ? L"—" : std::to_wstring(view.rtt) + L" ms";
        const auto rate = view.fps < 1 ? L"—" : std::to_wstring(view.fps) + L" FPS";
        const ARGB route_color = view.route == L"中继" ? theme::terracotta
                               : view.route == L"P2P" ? theme::azure
                               : (view.route == L"局域网" || view.route == L"直连") ? theme::sky
                               : theme::paper;
        const ARGB delay_color = view.rtt < 0 ? theme::paper
                               : (view.rtt < 30 ? theme::sky : (view.rtt < 80 ? theme::sun : theme::coral));
        auto stat = [&](int x, const wchar_t* name, const std::wstring& value, ARGB value_color) {
            theme::box(g, float(x), 262.f, 98.f, 62.f, 14.f, theme::stat_fill);
            theme::box(g, float(x) + 0.5f, 262.5f, 97.f, 61.f, 14.f, theme::stat_rim, 1.0f);
            theme::label(g, name, float(x + 9), 269.f, 80.f, 16.f, 11.5f, theme::label_mist);
            theme::label(g, value, float(x + 9), 287.f, 80.f, 30.f, 15.f, value_color, true);
        };
        stat(left, L"连接方式", view.route.empty() ? L"—" : view.route, route_color);
        stat(left + 107, L"往返延迟", delay, delay_color);
        stat(left + 214, L"目标帧率", rate, theme::paper);
        break;
    }
    default: {
        auto state = g.Save();
        g.TranslateTransform(center_x - 50.f, 142.f);
        devices(g);
        g.Restore(state);
        if (view.phase == Phase::idle) {
            title(L"远程访问", 194);
            message(L"开启后在控制端输入本机 ID 与密码即可连接", 238);
            if (!view.message.empty()) message(view.message, 268);
        } else {
            const auto text = view.phase == Phase::error ? L"连接失败" :
                              view.phase == Phase::starting ? L"正在连接服务器…" : L"正在断开连接…";
            title(text, 194);
            if (!view.message.empty()) {
                Font font(L"Microsoft YaHei UI", 13.5f, FontStyleRegular, UnitPixel);
                StringFormat fmt;
                fmt.SetAlignment(StringAlignmentCenter);
                SolidBrush drop(theme::shadow_ink);
                g.DrawString(view.message.c_str(), -1, &font,
                             RectF(float(left), 239.f, float(form_width), 82.f), &fmt, &drop);
                SolidBrush brush(theme::muted);
                g.DrawString(view.message.c_str(), -1, &font,
                             RectF(float(left), 238.f, float(form_width), 82.f), &fmt, &brush);
            }
        }
    }
    }
}
} // namespace sailframe::ui
