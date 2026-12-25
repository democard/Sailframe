#pragma once

#include "nv12.h"
#include <cstdint>
#include <memory>

namespace sailframe::media {

// Primary-monitor Windows Graphics Capture session with cursor capture
// explicitly disabled (`IsCursorCaptureEnabled = false`). Returns nullptr on
// creation when cursor suppression is unsupported so the caller falls back to DXGI.
class WgcCapture final {
public:
    static std::unique_ptr<WgcCapture> create(ID3D11Device* device, HMONITOR monitor,
                                              UINT expected_width, UINT expected_height);
    ~WgcCapture();

    WgcCapture(const WgcCapture&) = delete;
    WgcCapture& operator=(const WgcCapture&) = delete;

    // Read the texture while its pool frame is checked out. The capture
    // timestamp is a WinRT TimeSpan (100 ns ticks), not the time of polling.
    bool update_latest(Nv12& frames, Nv12::Update& converted, std::int64_t& present_100ns);

private:
    struct Impl;
    explicit WgcCapture(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace sailframe::media
