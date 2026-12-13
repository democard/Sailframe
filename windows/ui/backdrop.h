#pragma once
#include "harbor_video.h"
#include "panel.h"
#include "theme.h"
#include <memory>
#include <vector>

namespace sailframe::ui {
// Owns the Harbor scene (looped video + static fallback) and composes the
// frosted card backdrop onto a persistent 32bpp DIB for low-CPU blitting.
class Backdrop {
public:
    ~Backdrop();

    bool load(HINSTANCE instance);
    bool has_video() const { return video_.ready(); }
    void ensure(UINT dpi, const Panel& panel);
    bool advance_frame(UINT dpi, const Panel& panel);

    HDC dc() const { return backdrop_dib_.dc; }
    int pixel_width() const { return backdrop_dib_.w; }
    int pixel_height() const { return backdrop_dib_.h; }

private:
    void blur_card_and_overlay(UINT dpi);
    void compose_static_fallback(UINT dpi);
    void compose_video_frame(UINT dpi);

    IStream* art_stream_ = nullptr;
    std::unique_ptr<Gdiplus::Bitmap> art_;
    HarborVideo video_;
    theme::DibSurface backdrop_dib_;
    theme::DibSurface overlay_dib_;
    std::vector<int> map_x_;
    std::vector<int> map_y_;
    int map_sw_ = 0;
    int map_sh_ = 0;
    std::vector<uint32_t> small_blur_;
    int blur_w_ = 0;
    int blur_h_ = 0;
    UINT dpi_ = 0;
};
} // namespace sailframe::ui
