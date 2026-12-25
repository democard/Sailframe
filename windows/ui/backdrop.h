#pragma once
#include "harbor_video.h"
#include "panel.h"
#include "theme.h"
#include <memory>
#include <vector>

namespace sailframe::ui {
// Owns the Moon Tide scene (looped video + static fallback) and composes the
// frosted portal backdrop onto a persistent 32bpp DIB for low-CPU blitting.
class Backdrop {
public:
    ~Backdrop();

    bool load(HINSTANCE instance);
    bool can_animate() const { return has_video_res_; }
    bool ensure(UINT dpi, const Panel& panel);
    bool advance_frame(UINT dpi, const Panel& panel);
    void release_video();
    void trim_surfaces();

    HDC dc() const { return backdrop_dib_.dc; }
    int pixel_width() const { return backdrop_dib_.w; }
    int pixel_height() const { return backdrop_dib_.h; }

private:
    bool ensure_art();
    void blur_card_and_overlay(UINT dpi);
    void compose_static_fallback(UINT dpi);
    void compose_video_frame(UINT dpi);

    HINSTANCE instance_ = nullptr;
    bool has_video_res_ = false;
    IStream* art_stream_ = nullptr;
    std::unique_ptr<Gdiplus::Bitmap> art_;
    HINSTANCE video_source_ = nullptr;
    HarborVideo video_;
    theme::DibSurface backdrop_dib_;
    theme::DibSurface overlay_dib_;
    std::vector<int> map_x_;
    std::vector<int> map_y_;
    int map_sw_ = 0;
    int map_sh_ = 0;
    std::vector<uint32_t> small_blur_;
    std::vector<int> blur_x_;
    std::vector<uint8_t> portal_mask_;
    int blur_w_ = 0;
    int blur_h_ = 0;
    int mask_w_ = 0;
    int mask_h_ = 0;
    UINT dpi_ = 0;
};
} // namespace sailframe::ui
