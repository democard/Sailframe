#include "backdrop.h"
#include <shlwapi.h>
#include <algorithm>
#include <utility>

namespace sailframe::ui {
using namespace Gdiplus;

Backdrop::~Backdrop() {
    trim_surfaces();
}

bool Backdrop::load(HINSTANCE instance) {
    if (!FindResource(instance, MAKEINTRESOURCE(102), RT_RCDATA)) return false;
    instance_ = instance;
    has_video_res_ = FindResource(instance, MAKEINTRESOURCE(103), RT_RCDATA) != nullptr;
    video_source_ = has_video_res_ ? instance : nullptr;
    return true;
}

bool Backdrop::ensure_art() {
    if (art_) return true;
    if (!instance_) return false;
    auto resource = FindResource(instance_, MAKEINTRESOURCE(102), RT_RCDATA);
    if (!resource) return false;
    HGLOBAL loaded = LoadResource(instance_, resource);
    const auto* data = loaded ? static_cast<const BYTE*>(LockResource(loaded)) : nullptr;
    if (!data) return false;
    art_stream_ = SHCreateMemStream(data, SizeofResource(instance_, resource));
    if (!art_stream_) return false;
    art_ = std::make_unique<Bitmap>(art_stream_);
    if (art_->GetLastStatus() != Ok) {
        art_.reset();
        art_stream_->Release();
        art_stream_ = nullptr;
        return false;
    }
    return true;
}

void Backdrop::release_video() {
    video_.close();
    video_source_ = has_video_res_ ? instance_ : nullptr;
}

void Backdrop::trim_surfaces() {
    release_video();
    backdrop_dib_.reset();
    overlay_dib_.reset();
    art_.reset();
    if (art_stream_) {
        art_stream_->Release();
        art_stream_ = nullptr;
    }
    map_x_.clear();
    map_x_.shrink_to_fit();
    map_y_.clear();
    map_y_.shrink_to_fit();
    small_blur_.clear();
    small_blur_.shrink_to_fit();
    blur_x_.clear();
    blur_x_.shrink_to_fit();
    portal_mask_.clear();
    portal_mask_.shrink_to_fit();
    map_sw_ = map_sh_ = 0;
    blur_w_ = blur_h_ = 0;
    mask_w_ = mask_h_ = 0;
    dpi_ = 0;
}

bool Backdrop::ensure(UINT dpi, const Panel& panel) {
    const int pw = MulDiv(width, dpi, 96);
    const int ph = MulDiv(height, dpi, 96);
    if (backdrop_dib_.bits && overlay_dib_.dc &&
        backdrop_dib_.w == pw && backdrop_dib_.h == ph && dpi_ == dpi) {
        return false;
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

        LinearGradientBrush top_tint(PointF{0.f, 0.f}, PointF{0.f, float(height) * 0.14f},
                                     Color(0x59171532), Color(0x00171532));
        og.FillRectangle(&top_tint, RectF(0.f, 0.f, float(width), float(height) * 0.14f));
        LinearGradientBrush bot_tint(PointF{0.f, float(height) * 0.78f}, PointF{0.f, float(height)},
                                     Color(0x00191631), Color(0x71191631));
        og.FillRectangle(&bot_tint, RectF(0.f, float(height) * 0.78f,
                                          float(width), float(height) * 0.22f));
        LinearGradientBrush right_tint(PointF{float(width) * 0.28f, 0.f}, PointF{float(width), 0.f},
                                       Color(0x001a1a3e), Color(0x561a1a3e));
        Color rcols[] = {Color(0x001a1a3e), Color(0x0d1a1a3e), Color(0x561a1a3e)};
        REAL rpos[] = {0.0f, 0.22f, 1.0f};
        right_tint.SetInterpolationColors(rcols, rpos, 3);
        og.FillRectangle(&right_tint, RectF(float(width) * 0.28f, 0.f,
                                            float(width) * 0.72f, float(height)));
        panel.paint_glass(og);
    }

    const int bx = std::clamp(MulDiv(card_x, dpi, 96), 0, pw);
    const int by = std::clamp(MulDiv(card_y, dpi, 96), 0, ph);
    const int bw = std::clamp(MulDiv(card_w, dpi, 96), 0, pw - bx);
    const int bh = std::clamp(MulDiv(card_h, dpi, 96), 0, ph - by);
    mask_w_ = bw;
    mask_h_ = bh;
    blur_x_.resize(bw);
    for (int x = 0; x < bw; ++x)
        blur_x_[x] = (x * (blur_w_ - 1) * 256) / std::max(1, bw - 1);
    portal_mask_.assign(static_cast<size_t>(bw) * bh, 0);
    if (bw > 0 && bh > 0) {
        theme::DibSurface mask_dib;
        if (mask_dib.ensure(bw, bh, PixelFormat32bppPARGB) && mask_dib.gdi) {
            Graphics mg(mask_dib.gdi.get());
            mg.Clear(Color(0x00000000));
            mg.SetSmoothingMode(SmoothingModeAntiAlias);
            mg.ScaleTransform(dpi / 96.f, dpi / 96.f);
            mg.TranslateTransform(-float(card_x), -float(card_y));
            GraphicsPath portal_path;
            panel.build_portal_clip(portal_path);
            SolidBrush opaque(Color(0xffffffff));
            mg.FillPath(&opaque, &portal_path);
            const size_t total = static_cast<size_t>(bw) * bh;
            for (size_t i = 0; i < total; ++i) {
                if ((mask_dib.bits[i] >> 24) >= 128) portal_mask_[i] = 1;
            }
        }
    }

    if (video_.ready()) {
        compose_video_frame(dpi);
    } else {
        compose_static_fallback(dpi);
    }
    return true;
}

bool Backdrop::advance_frame(UINT dpi, const Panel& panel) {
    if (video_source_) {
        if (!video_.open(std::exchange(video_source_, nullptr))) return false;
    } else if (!video_.next_frame()) {
        return false;
    }
    // A resize already composed this frame along with the new mask.
    if (!ensure(dpi, panel)) compose_video_frame(dpi);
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
        const bool has_mask = mask_w_ == bw && mask_h_ == bh && portal_mask_.size() == static_cast<size_t>(bw) * bh;
        for (int dy = 0; dy < bh; ++dy) {
            const int fy = (dy * (sh - 1) * 256) / std::max(1, bh - 1);
            const int y0 = std::min(sh - 1, fy >> 8);
            const int y1 = std::min(sh - 1, y0 + 1);
            const int wy = fy & 255;
            const uint32_t* s0 = small_blur_.data() + static_cast<size_t>(y0) * sw;
            const uint32_t* s1 = small_blur_.data() + static_cast<size_t>(y1) * sw;
            uint32_t* dst = backdrop_dib_.bits + static_cast<size_t>(by + dy) * pw + bx;
            const uint8_t* mrow = has_mask ? portal_mask_.data() + static_cast<size_t>(dy) * bw : nullptr;

            for (int dx = 0; dx < bw; ++dx) {
                if (mrow && !mrow[dx]) continue;
                const int fx = blur_x_[dx];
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
    if (!ensure_art() || !backdrop_dib_.gdi) return;
    const int pw = backdrop_dib_.w, ph = backdrop_dib_.h;
    const float iw = float(art_->GetWidth()), ih = float(art_->GetHeight());
    if (iw <= 0.f || ih <= 0.f) return;
    const float cover = (float(pw) / iw > float(ph) / ih) ? float(pw) / iw : float(ph) / ih;
    const float cw = float(pw) / cover, ch = float(ph) / cover;
    const float sx = (iw - cw) * 0.28f, sy = (ih - ch) * 0.48f;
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
        const float ox = (float(sw) - cw) * 0.28f, oy = (float(sh) - ch) * 0.48f;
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
