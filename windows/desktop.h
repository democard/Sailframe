#pragma once
#include "frame_pump.h"
#include <d3d11.h>
#include <dxgi1_2.h>

namespace sailframe {
// The acquired texture is valid only inside submit. Copy into encoder-owned
// storage before returning when encoding asynchronously.
struct DesktopFrame {
    ID3D11Texture2D& texture;
    DXGI_MODE_ROTATION rotation;
    DXGI_OUTDUPL_FRAME_INFO info;
    Slot slot;
};

struct Encoder {
    std::function<bool()> ready;
    std::function<void(const DesktopFrame&)> submit;
};

Counts capture_desktop(FramePump&, IDXGIOutput1&, ID3D11Device&, const Encoder&);
Counts capture_frames(FramePump&, IDXGIOutputDuplication&, const Encoder&);
} // namespace sailframe
