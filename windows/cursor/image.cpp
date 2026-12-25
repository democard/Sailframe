#include "image.h"
#include <wincodec.h>
#include <wincrypt.h>
#include <wrl/client.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstring>
#include <vector>

namespace sailframe {
namespace {
using Microsoft::WRL::ComPtr;
struct Pixel { BYTE b, g, r, a; };

struct Hotspot : ICONINFO {
    Hotspot() : ICONINFO{} {}
    ~Hotspot() {
        if (hbmColor) DeleteObject(hbmColor);
        if (hbmMask) DeleteObject(hbmMask);
    }
};

struct Canvas {
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP dib = nullptr;
    ~Canvas() {
        if (dc) DeleteDC(dc);
        if (dib) DeleteObject(dib);
    }
};

// Draw only the cursor on two solid backgrounds. Their difference reconstructs
// alpha for both modern colour cursors and older AND/XOR monochrome masks.
std::vector<Pixel> raster(HCURSOR cursor, int w, int h) {
    Canvas canvas;
    if (!canvas.dc) return {};
    BITMAPINFO format{};
    format.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -2 * h, 1, 32, BI_RGB};
    void* bits = nullptr;
    canvas.dib = CreateDIBSection(canvas.dc, &format, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!canvas.dib || !SelectObject(canvas.dc, canvas.dib)) return {};

    const int count = w * h;
    auto* black = static_cast<Pixel*>(bits);
    auto* white = black + count;
    std::fill_n(black, count, Pixel{0, 0, 0, 255});
    std::fill_n(white, count, Pixel{255, 255, 255, 255});
    if (!DrawIconEx(canvas.dc, 0, 0, cursor, w, h, 0, nullptr, DI_NORMAL) ||
        !DrawIconEx(canvas.dc, 0, h, cursor, w, h, 0, nullptr, DI_NORMAL) ||
        !GdiFlush()) return {};

    std::vector<Pixel> pixels(count);
    for (int i = 0; i < count; ++i) {
        const auto p = black[i];
        int alpha = 255 + p.g - white[i].g;
        if (alpha <= 0) continue;
        if (alpha > 255) {
            // PNG cannot invert desktop pixels. Keep XOR strokes readable on
            // dark backgrounds with a white edge around the black stroke.
            pixels[i] = {0, 0, 0, 255};
            auto edge = [&](int j) {
                if (!pixels[j].a) pixels[j] = {255, 255, 255, 255};
            };
            if (i % w) edge(i - 1);
            if (i % w + 1 < w) edge(i + 1);
            if (i >= w) edge(i - w);
            if (i + w < count) edge(i + w);
            continue;
        }
        auto straight = [alpha](BYTE v) {
            return BYTE(std::min(255, (v * 255 + alpha / 2) / alpha));
        };
        pixels[i] = {straight(p.b), straight(p.g), straight(p.r), BYTE(alpha)};
    }
    return pixels;
}

struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

std::string encode(std::vector<Pixel>& pixels, int w, int h) {
    Apartment com;
    if (FAILED(com.result) && com.result != RPC_E_CHANGED_MODE) return {};
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> png;
    ComPtr<IWICBitmapFrameEncode> frame;
    auto format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) ||
        FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &png)) ||
        FAILED(png->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(png->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->SetSize(w, h)) || FAILED(frame->SetPixelFormat(&format)) ||
        format != GUID_WICPixelFormat32bppBGRA ||
        FAILED(frame->WritePixels(h, w * 4, w * h * 4, reinterpret_cast<BYTE*>(pixels.data()))) ||
        FAILED(frame->Commit()) || FAILED(png->Commit())) return {};

    // CursorImage caps the base64 string at 64 KiB.
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart > 48 * 1024 ||
        FAILED(stream->Seek({}, STREAM_SEEK_SET, nullptr))) return {};
    DWORD size = stat.cbSize.LowPart;
    std::vector<BYTE> bytes(size);
    if (stream->Read(bytes.data(), size, nullptr) != S_OK) return {};
    DWORD capacity = 4 * ((size + 2) / 3) + 1;
    std::string result(capacity, '\0');
    if (!CryptBinaryToStringA(bytes.data(), size, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                              result.data(), &capacity)) return {};
    result.resize(capacity);
    return result;
}
uint64_t fnv1a_bytes(uint64_t hash, const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

uint64_t hash_cursor(int w, int h, DWORD hot_x, DWORD hot_y, const std::vector<Pixel>& pixels) {
    uint64_t hash = 14695981039346656037ull;
    hash = fnv1a_bytes(hash, &w, sizeof(w));
    hash = fnv1a_bytes(hash, &h, sizeof(h));
    hash = fnv1a_bytes(hash, &hot_x, sizeof(hot_x));
    hash = fnv1a_bytes(hash, &hot_y, sizeof(hot_y));
    if (!pixels.empty()) {
        hash = fnv1a_bytes(hash, pixels.data(), pixels.size() * sizeof(Pixel));
    }
    return hash ? hash : 1;
}
} // namespace

CursorBitmap cursor_bitmap(HCURSOR cursor, const std::string& id) {
    Hotspot icon;
    BITMAP bitmap{};
    if (!GetIconInfo(cursor, &icon) ||
        !GetObjectW(icon.hbmColor ? icon.hbmColor : icon.hbmMask, sizeof(bitmap), &bitmap))
        return {};
    const int w = bitmap.bmWidth, h = icon.hbmColor ? bitmap.bmHeight : bitmap.bmHeight / 2;
    if (w <= 0 || h <= 0 || w > 256 || h > 256) return {};
    auto pixels = raster(cursor, w, h);
    if (pixels.empty()) return {};
    const DWORD hot_x = std::min(icon.xHotspot, DWORD(w));
    const DWORD hot_y = std::min(icon.yHotspot, DWORD(h));
    const uint64_t content_hash = hash_cursor(w, h, hot_x, hot_y, pixels);
    auto png = encode(pixels, w, h);
    if (png.empty()) return {{}, content_hash};
    return {
        nlohmann::json{
            {"type", 20}, {"encoding", "png"}, {"image_id", id}, {"data", std::move(png)},
            {"width", w}, {"height", h}, {"scale_factor", 1.0},
            {"hotspot_x", hot_x}, {"hotspot_y", hot_y}
        }.dump(),
        content_hash
    };
}

std::string cursor_image(HCURSOR cursor, const std::string& id) {
    return cursor_bitmap(cursor, id).payload;
}
} // namespace sailframe
