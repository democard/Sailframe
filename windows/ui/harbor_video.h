#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>

struct IStream;
struct IMFByteStream;
struct IMFSourceReader;

namespace sailframe::ui {
// Decodes embedded H.264 Moon Tide loop MP4 in-memory via Windows Media Foundation
// into an opaque top-down BGRX pixel buffer, looping seamlessly without temp files.
class HarborVideo {
public:
    HarborVideo() = default;
    ~HarborVideo();
    HarborVideo(const HarborVideo&) = delete;
    HarborVideo& operator=(const HarborVideo&) = delete;

    bool open(HINSTANCE instance);
    bool next_frame();
    void close();
    bool ready() const { return ready_; }
    const uint8_t* pixels() const { return pixels_.data(); }
    int frame_width() const { return int(width_); }
    int frame_height() const { return int(height_); }

private:
    bool update_media_format();
    bool read_sample(bool allow_seek);
    void release();

    bool mf_started_ = false;
    bool ready_ = false;
    UINT32 raw_width_ = 0;
    UINT32 raw_height_ = 0;
    UINT32 crop_x_ = 0;
    UINT32 crop_y_ = 0;
    UINT32 width_ = 0;
    UINT32 height_ = 0;
    LONG default_stride_ = 0;
    IStream* mem_stream_ = nullptr;
    IMFByteStream* byte_stream_ = nullptr;
    IMFSourceReader* reader_ = nullptr;
    std::vector<uint8_t> pixels_;
};
} // namespace sailframe::ui
