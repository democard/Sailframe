#include "desktop.h"
#include <wrl/client.h>
#include <system_error>

namespace sailframe {
using Microsoft::WRL::ComPtr;

namespace {
void check(HRESULT status, const char* operation) {
    if (FAILED(status))
        throw std::system_error(static_cast<int>(status), std::system_category(), operation);
}
} // namespace

Counts capture_desktop(FramePump& pump, IDXGIOutput1& selected, ID3D11Device& device,
                       const Encoder& encoder) {
    ComPtr<IDXGIOutputDuplication> source;
    check(selected.DuplicateOutput(&device, source.GetAddressOf()), "DuplicateOutput");
    return capture_frames(pump, *source.Get(), encoder);
}

Counts capture_frames(FramePump& pump, IDXGIOutputDuplication& source, const Encoder& encoder) {
    if (!encoder.ready || !encoder.submit) throw std::invalid_argument("Incomplete encoder");
    DXGI_OUTDUPL_DESC desc{};
    source.GetDesc(&desc);
    bool first = true;

    return pump.run([&](Slot slot) {
        // Leave the latest desktop change in DXGI until the encoder can consume it.
        if (!encoder.ready()) return Result::busy;
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> resource;
        HRESULT hr = source.AcquireNextFrame(0, &info, resource.GetAddressOf());
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return Result::idle;
        check(hr, "AcquireNextFrame");

        struct Lease {
            IDXGIOutputDuplication& owner;
            ~Lease() { owner.ReleaseFrame(); }
        } lease{source};

        // Cursor-only notifications have no new desktop pixels.
        if (!first && info.LastPresentTime.QuadPart == 0) return Result::idle;
        ComPtr<ID3D11Texture2D> texture;
        check(resource.As(&texture), "Desktop texture");
        encoder.submit({*texture.Get(), desc.Rotation, info, slot});
        first = false;
        return Result::submitted;
    });
}
} // namespace sailframe
