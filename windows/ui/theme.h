#pragma once
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdint>
#include <memory>
#include <string>

namespace sailframe::ui::theme {
constexpr Gdiplus::ARGB white = 0xfff8fbfc;
constexpr Gdiplus::ARGB muted = 0xffbed2dc;
constexpr Gdiplus::ARGB label_mint = 0xffc9dde6;
constexpr Gdiplus::ARGB shadow_ink = 0xb8001019;

constexpr Gdiplus::ARGB accent = 0xfff6d99a;

constexpr Gdiplus::ARGB mint = 0xff5fd1a5;
constexpr Gdiplus::ARGB mint_bg = 0x4809202d;
constexpr Gdiplus::ARGB mint_rim = 0x36e6f2f8;
constexpr Gdiplus::ARGB mint_text = 0xffeef6f9;

constexpr Gdiplus::ARGB amber = 0xfffcd34d;
constexpr Gdiplus::ARGB amber_bg = 0x52291c08;
constexpr Gdiplus::ARGB amber_rim = 0x55fde68a;
constexpr Gdiplus::ARGB amber_text = 0xfffef3c7;

constexpr Gdiplus::ARGB coral = 0xfffca5a5;
constexpr Gdiplus::ARGB coral_bg = 0x583b1212;
constexpr Gdiplus::ARGB coral_rim = 0x58fecaca;
constexpr Gdiplus::ARGB coral_text = 0xfffee2e2;

constexpr Gdiplus::ARGB idle_dot = 0xffccd9d8;
constexpr Gdiplus::ARGB idle_bg = 0x42072b39;
constexpr Gdiplus::ARGB idle_rim = 0x2ceefdf0;
constexpr Gdiplus::ARGB idle_text = 0xffe2e9e8;

constexpr Gdiplus::ARGB gold_top = 0xfffff0cd;
constexpr Gdiplus::ARGB gold_bot = 0xfff6dca6;
constexpr Gdiplus::ARGB gold_rim = 0xfffff3d9;
constexpr Gdiplus::ARGB gold_ink = 0xff183137;

constexpr Gdiplus::ARGB field_fill = 0x62081c29;
constexpr Gdiplus::ARGB field_rim = 0x2ae6f2f8;
constexpr Gdiplus::ARGB field_sep = 0x22e6f2f8;

constexpr Gdiplus::ARGB stat_fill = 0x82091e2c;
constexpr Gdiplus::ARGB stat_rim = 0x2ae6f2f8;

constexpr Gdiplus::ARGB popup_top = 0xff112838;
constexpr Gdiplus::ARGB popup_bot = 0xff091924;
constexpr Gdiplus::ARGB popup_rim = 0x52e2eef4;

constexpr Gdiplus::ARGB danger_fill = 0x88914837;
constexpr Gdiplus::ARGB danger_hover = 0xaaa84a3c;
constexpr Gdiplus::ARGB danger_press = 0xc07d2c22;
constexpr Gdiplus::ARGB danger_rim = 0x8cffdbc4;

inline void add_rounded(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float radius) {
    float d = 2.f * radius;
    if (d > w) d = w;
    if (d > h) d = h;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

inline void box(Gdiplus::Graphics& g, float x, float y, float w, float h, float radius,
                Gdiplus::ARGB tone, float line = 0) {
    Gdiplus::GraphicsPath path;
    add_rounded(path, x, y, w, h, radius);
    if (line > 0) {
        Gdiplus::Pen pen(tone, line);
        g.DrawPath(&pen, &path);
    } else {
        Gdiplus::SolidBrush brush(tone);
        g.FillPath(&brush, &path);
    }
}

inline void grad_box(Gdiplus::Graphics& g, float x, float y, float w, float h, float radius,
                     Gdiplus::ARGB top, Gdiplus::ARGB bottom, float line = 0, Gdiplus::ARGB rim = 0) {
    Gdiplus::GraphicsPath path;
    add_rounded(path, x, y, w, h, radius);
    Gdiplus::LinearGradientBrush fill(Gdiplus::PointF{x, y}, Gdiplus::PointF{x, y + h},
                                      Gdiplus::Color(top), Gdiplus::Color(bottom));
    g.FillPath(&fill, &path);
    if (line > 0 && rim != 0) {
        Gdiplus::Pen pen(rim, line);
        g.DrawPath(&pen, &path);
    }
}

inline void label(Gdiplus::Graphics& g, const std::wstring& value, float x, float y, float w, float h,
                  float size, Gdiplus::ARGB color = white, bool bold = false,
                  Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear,
                  const wchar_t* font = L"Microsoft YaHei UI", bool shadow = true) {
    Gdiplus::Font face(font, size, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                       Gdiplus::UnitPixel);
    Gdiplus::StringFormat format(Gdiplus::StringFormatFlagsNoWrap);
    format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    format.SetAlignment(align);
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    if (shadow) {
        Gdiplus::SolidBrush drop(shadow_ink);
        Gdiplus::RectF drop_area{x, y + 1.f, w, h};
        g.DrawString(value.c_str(), int(value.size()), &face, drop_area, &format, &drop);
    }
    Gdiplus::SolidBrush brush(color);
    Gdiplus::RectF area{x, y, w, h};
    g.DrawString(value.c_str(), int(value.size()), &face, area, &format, &brush);
}

inline void shield_icon(Gdiplus::Graphics& g, int x, int y) {
    Gdiplus::Pen pen(label_mint, 1.4f);
    pen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::PointF pts[] = {
        {float(x + 7), float(y + 1)},
        {float(x + 1), float(y + 3.5f)},
        {float(x + 1), float(y + 8)},
        {float(x + 7), float(y + 13.5f)},
        {float(x + 13), float(y + 8)},
        {float(x + 13), float(y + 3.5f)},
    };
    g.DrawPolygon(&pen, pts, 6);
    g.DrawLine(&pen, x + 4, y + 7, x + 6, y + 9);
    g.DrawLine(&pen, x + 6, y + 9, x + 10, y + 5);
}

inline void draw_close_x(Gdiplus::Graphics& g, float cx, float cy, float half,
                         Gdiplus::ARGB color, float width = 1.7f) {
    Gdiplus::Pen pen(color, width);
    pen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
    g.DrawLine(&pen, cx - half, cy - half, cx + half, cy + half);
    g.DrawLine(&pen, cx + half, cy - half, cx - half, cy + half);
}

inline void apply_rounded_region(HWND hwnd, int pw, int ph, int diameter) {
    if (HRGN rgn = CreateRoundRectRgn(0, 0, pw + 1, ph + 1, diameter, diameter)) {
        if (!SetWindowRgn(hwnd, rgn, TRUE)) DeleteObject(rgn);
    }
}

inline void run_modal_loop(const bool& closed) {
    MSG msg{};
    while (!closed) {
        const BOOL ret = GetMessage(&msg, nullptr, 0, 0);
        if (ret < 0) break;
        if (ret == 0) {
            // Preserve WM_QUIT for the outer application loop.
            PostQuitMessage(int(msg.wParam));
            break;
        }
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
}

struct DibSurface {
    HDC dc = nullptr;
    HBITMAP dib = nullptr;
    HGDIOBJ old = nullptr;
    uint32_t* bits = nullptr;
    int w = 0;
    int h = 0;
    std::unique_ptr<Gdiplus::Bitmap> gdi;

    ~DibSurface() { reset(); }

    void reset() {
        gdi.reset();
        if (dc && old) SelectObject(dc, old);
        if (dib) DeleteObject(dib);
        if (dc) DeleteDC(dc);
        dc = nullptr;
        dib = nullptr;
        old = nullptr;
        bits = nullptr;
        w = h = 0;
    }

    bool ensure(int width, int height, Gdiplus::PixelFormat fmt) {
        if (dc && bits && w == width && h == height) return true;
        reset();
        if (width <= 0 || height <= 0) return false;
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = width;
        bmi.bmiHeader.biHeight = -height;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        HDC screen = GetDC(nullptr);
        dc = CreateCompatibleDC(screen);
        void* raw = nullptr;
        dib = dc ? CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &raw, nullptr, 0) : nullptr;
        ReleaseDC(nullptr, screen);
        if (!dc || !dib || !raw) {
            reset();
            return false;
        }
        old = SelectObject(dc, dib);
        bits = static_cast<uint32_t*>(raw);
        w = width;
        h = height;
        gdi = std::make_unique<Gdiplus::Bitmap>(w, h, w * 4, fmt, reinterpret_cast<BYTE*>(bits));
        if (gdi->GetLastStatus() != Gdiplus::Ok) {
            reset();
            return false;
        }
        return true;
    }
};
} // namespace sailframe::ui::theme
