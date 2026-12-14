#include "backdrop.h"
#include <shlwapi.h>
#include <algorithm>

namespace sailframe::ui {
using namespace Gdiplus;

Backdrop::~Backdrop() {
    art_.reset();
    if (art_stream_) {
        art_stream_->Release();
        art_stream_ = nullptr;
    }
}

bool Backdrop::load(HINSTANCE instance) {
    auto resource = FindResource(instance, MAKEINTRESOURCE(102), RT_RCDATA);
    if (!resource) return false;
    HGLOBAL loaded = LoadResource(instance, resource);
    const auto* data = loaded ? static_cast<const BYTE*>(LockResource(loaded)) : nullptr;
    if (!data) return false;
    art_stream_ = SHCreateMemStream(data, SizeofResource(instance, resource));
    if (!art_stream_) return false;
    art_ = std::make_unique<Bitmap>(art_stream_);
    if (art_->GetLastStatus() != Ok) return false;
    video_.open(instance);
    return true;
}

void Backdrop::ensure(UINT dpi, const Panel& panel) {
    const int pw = MulDiv(width, dpi, 96);
    const int ph = MulDiv(height, dpi, 96);
    if (backdrop_dib_.bits && overlay_dib_.dc &&
        backdrop_dib_.w == pw && backdrop_dib_.h == ph && dpi_ == dpi) {
        return;
    }
    backdrop_dib_.ensure(pw, ph, PixelFormat32bppRGB);
    overlay_dib_.ensure(pw, ph, PixelFormat32bppPARGB);
    map_sw_ = map_sh_ = 0;
    blur_w_ = std::max(1, MulDiv(card_w, dpi, 96) / 8);
    blur_h_ = std::max(1, MulDiv(card_h, dpi, 96) / 8);
    small_blur_.assign(static_cast<size_t>(blur_w_) * blur_h_, 0);
    dpi_ = dpi;

    if (overlay_dib_.gdi) {
        Graphics og(overlay_dib_.gdi.get());
        og.Clear(Color(0x00000000));
        og.SetSmoothingMode(SmoothingModeAntiAlias);
        og.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        og.ScaleTransform(dpi / 96.f, dpi / 96.f);

        LinearGradientBrush top_tint(PointF{0.f, 0.f}, PointF{0.f, float(height) * 0.32f},
                                     Color(0x4c091826), Color(0x00091826));
        og.FillRectangle(&top_tint, RectF(0.f, 0.f, float(width), float(height) * 0.32f));
        LinearGradientBrush bot_tint(PointF{0.f, float(height) * 0.70f}, PointF{0.f, float(height)},
                                     Color(0x0007131e), Color(0x6407131e));
        og.FillRectangle(&bot_tint, RectF(0.f, float(height) * 0.70f,
                                          float(width), float(height) * 0.30f));
        LinearGradientBrush right_tint(PointF{float(width) * 0.44f, 0.f}, PointF{float(width), 0.f},
                                       Color(0x0007131e), Color(0x3407131e));
        og.FillRectangle(&right_tint, RectF(float(width) * 0.44f, 0.f,
                                            float(width) * 0.56f, float(height)));
        panel.paint_glass(og);
    }

    if (video_.ready()) {
        compose_video_frame(dpi);
    } else {
        compose_static_fallback(dpi);
    }
}

bool Backdrop::advance_frame(UINT dpi, const Panel& panel) {
    if (!video_.next_frame()) return false;
    ensure(dpi, panel);
    compose_video_frame(dpi);
    return true;
}

void Backdrop::blur_card_and_overlay(UINT dpi) {
    if (!backdrop_dib_.bits || !backdrop_dib_.dc || !overlay_dib_.dc) return;
    const int pw = backdrop_dib_.w, ph = backdrop_dib_.h;
    const int bx = std::clamp(MulDiv(card_x, dpi, 96), 0, pw);
    const int by = std::clamp(MulDiv(card_y, dpi, 96), 0, ph);
    const int bw = std::clamp(MulDiv(card_w, dpi, 96), 0, pw - bx);
    const int bh = std::clamp(MulDiv(card_h, dpi, 96), 0, ph - by);
    const int sw = blur_w_, sh = blur_h_;
    if (bw > 0 && bh > 0 && sw > 0 && sh > 0) {
        for (int sy = 0; sy < sh; ++sy) {
            const int y0 = by + (sy * bh) / sh;
            const int y1 = std::min(by + bh - 1, y0 + std::max(1, bh / sh / 2));
            const uint32_t* r0 = backdrop_dib_.bits + static_cast<size_t>(y0) * pw;
            const uint32_t* r1 = backdrop_dib_.bits + static_cast<size_t>(y1) * pw;
            uint32_t* dst = small_blur_.data() + static_cast<size_t>(sy) * sw;
            for (int sx = 0; sx < sw; ++sx) {
                const int x0 = bx + (sx * bw) / sw;
                const int x1 = std::min(bx + bw - 1, x0 + std::max(1, bw / sw / 2));
                const uint32_t p00 = r0[x0], p01 = r0[x1], p10 = r1[x0], p11 = r1[x1];
                const uint32_t b = ((p00 & 0xffu) + (p01 & 0xffu) + (p10 & 0xffu) + (p11 & 0xffu) + 2u) >> 2;
                const uint32_t g = (((p00 >> 8) & 0xffu) + ((p01 >> 8) & 0xffu) +
                                    ((p10 >> 8) & 0xffu) + ((p11 >> 8) & 0xffu) + 2u) >> 2;
                const uint32_t r = (((p00 >> 16) & 0xffu) + ((p01 >> 16) & 0xffu) +
                                    ((p10 >> 16) & 0xffu) + ((p11 >> 16) & 0xffu) + 2u) >> 2;
                dst[sx] = 0xff000000u | (r << 16) | (g << 8) | b;
            }
        }
        const int rad = std::max(1, MulDiv(30, dpi, 96));
        const int r2 = rad * rad;
        for (int dy = 0; dy < bh; ++dy) {
            const int fy = (dy * (sh - 1) * 256) / std::max(1, bh - 1);
            const int y0 = std::min(sh - 1, fy >> 8);
            const int y1 = std::min(sh - 1, y0 + 1);
            const int wy = fy & 255;
            const uint32_t* s0 = small_blur_.data() + static_cast<size_t>(y0) * sw;
            const uint32_t* s1 = small_blur_.data() + static_cast<size_t>(y1) * sw;
            uint32_t* dst = backdrop_dib_.bits + static_cast<size_t>(by + dy) * pw + bx;

            int x_start = 0, x_end = bw;
            if (dy < rad) {
                const int cy = rad - dy;
                int trim = 0;
                while (trim < rad && (rad - trim) * (rad - trim) + cy * cy > r2) ++trim;
                x_start = trim;
                x_end = bw - trim;
            } else if (dy >= bh - rad) {
                const int cy = dy - (bh - 1 - rad);
                int trim = 0;
                while (trim < rad && (rad - trim) * (rad - trim) + cy * cy > r2) ++trim;
                x_start = trim;
                x_end = bw - trim;
            }
            for (int dx = x_start; dx < x_end; ++dx) {
                const int fx = (dx * (sw - 1) * 256) / std::max(1, bw - 1);
                const int x0 = std::min(sw - 1, fx >> 8);
                const int x1 = std::min(sw - 1, x0 + 1);
                const int wx = fx & 255;
                const uint32_t c00 = s0[x0], c01 = s0[x1], c10 = s1[x0], c11 = s1[x1];
                const int w00 = (256 - wx) * (256 - wy);
                const int w01 = wx * (256 - wy);
                const int w10 = (256 - wx) * wy;
                const int w11 = wx * wy;
                const uint32_t b = ((c00 & 0xffu) * w00 + (c01 & 0xffu) * w01 +
                                    (c10 & 0xffu) * w10 + (c11 & 0xffu) * w11) >> 16;
                const uint32_t g = (((c00 >> 8) & 0xffu) * w00 + ((c01 >> 8) & 0xffu) * w01 +
                                    ((c10 >> 8) & 0xffu) * w10 + ((c11 >> 8) & 0xffu) * w11) >> 16;
                const uint32_t r = (((c00 >> 16) & 0xffu) * w00 + ((c01 >> 16) & 0xffu) * w01 +
                                    ((c10 >> 16) & 0xffu) * w10 + ((c11 >> 16) & 0xffu) * w11) >> 16;
                dst[dx] = 0xff000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    AlphaBlend(backdrop_dib_.dc, 0, 0, pw, ph, overlay_dib_.dc, 0, 0, pw, ph, bf);
}

void Backdrop::compose_static_fallback(UINT dpi) {
    if (!art_ || !backdrop_dib_.gdi) return;
    const int pw = backdrop_dib_.w, ph = backdrop_dib_.h;
    const float iw = float(art_->GetWidth()), ih = float(art_->GetHeight());
    if (iw <= 0.f || ih <= 0.f) return;
    const float cover = (float(pw) / iw > float(ph) / ih) ? float(pw) / iw : float(ph) / ih;
    const float cw = float(pw) / cover, ch = float(ph) / cover;
    const float sx = (iw - cw) * 0.44f, sy = (ih - ch) * 0.50f;
    {
        Graphics bg(backdrop_dib_.gdi.get());
        bg.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        ImageAttributes attr;
        attr.SetWrapMode(WrapModeTileFlipXY);
        bg.DrawImage(art_.get(), RectF(0.f, 0.f, float(pw), float(ph)),
                     sx, sy, cw, ch, UnitPixel, &attr);
    }
    blur_card_and_overlay(dpi);
}

void Backdrop::compose_video_frame(UINT dpi) {
    if (!video_.ready() || !backdrop_dib_.bits) return;
    const int sw = video_.frame_width(), sh = video_.frame_height();
    const int pw = backdrop_dib_.w, ph = backdrop_dib_.h;
    if (sw <= 0 || sh <= 0 || pw <= 0 || ph <= 0) return;

    if (map_sw_ != sw || map_sh_ != sh || int(map_x_.size()) != pw || int(map_y_.size()) != ph) {
        const float cover = (float(pw) / sw > float(ph) / sh) ? float(pw) / sw : float(ph) / sh;
        const float cw = float(pw) / cover, ch = float(ph) / cover;
        const float ox = (float(sw) - cw) * 0.44f, oy = (float(sh) - ch) * 0.50f;
        map_x_.resize(pw);
        map_y_.resize(ph);
        for (int x = 0; x < pw; ++x) {
            map_x_[x] = std::clamp(int(ox + (float(x) + 0.5f) / cover), 0, sw - 1);
        }
        for (int y = 0; y < ph; ++y) {
            map_y_[y] = std::clamp(int(oy + (float(y) + 0.5f) / cover), 0, sh - 1);
        }
        map_sw_ = sw;
        map_sh_ = sh;
    }

    const auto* src = reinterpret_cast<const uint32_t*>(video_.pixels());
    uint32_t* dst = backdrop_dib_.bits;
    for (int y = 0; y < ph; ++y) {
        const uint32_t* srow = src + static_cast<size_t>(map_y_[y]) * sw;
        uint32_t* drow = dst + static_cast<size_t>(y) * pw;
        for (int x = 0; x < pw; ++x) {
            drow[x] = srow[map_x_[x]] | 0xff000000u;
        }
    }
    blur_card_and_overlay(dpi);
}
} // namespace sailframe::ui
