#include "desktop.h"
#include <wrl/client.h>
#include <array>
#include <system_error>
#include <algorithm>
#include <iostream>
#include <vector>

using namespace sailframe;
using Microsoft::WRL::ComPtr;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// Exercise the real acquire / submit / release path with a WARP texture.
// The test never enumerates an adapter or opens a desktop output.
class SyntheticOutput final : public IDXGIOutputDuplication {
public:
    ComPtr<IDXGIResource> texture;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> gpu;
    std::array<UINT, 32 * 32> pixels{};
    bool continuous{};
    int attempts{}, acquired{}, released{};
    bool lost{};

    SyntheticOutput() {
        ComPtr<ID3D11Device> device;
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                                       D3D11_SDK_VERSION, &device, nullptr, &context);
        require(SUCCEEDED(hr), "WARP initialization");
        for (UINT i = 0; i < pixels.size(); ++i) pixels[i] = 0xff000000u | i;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = desc.Height = 32;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{pixels.data(), 32 * sizeof(UINT), 0};
        require(SUCCEEDED(device->CreateTexture2D(&desc, &data, &gpu)), "test texture");
        require(SUCCEEDED(gpu.As(&texture)), "DXGI resource");
    }

    void STDMETHODCALLTYPE GetDesc(DXGI_OUTDUPL_DESC* desc) override {
        desc->Rotation = DXGI_MODE_ROTATION_IDENTITY;
    }
    HRESULT STDMETHODCALLTYPE AcquireNextFrame(UINT wait, DXGI_OUTDUPL_FRAME_INFO* info,
                                              IDXGIResource** resource) override {
        if (wait || acquired != released) return DXGI_ERROR_INVALID_CALL;
        if (lost) return DXGI_ERROR_ACCESS_LOST;
        ++attempts;
        if (!continuous && attempts == 2) return DXGI_ERROR_WAIT_TIMEOUT;
        if (continuous || attempts != 3) {
            std::rotate(pixels.begin(), pixels.begin() + 1, pixels.end());
            context->UpdateSubresource(gpu.Get(), 0, nullptr, pixels.data(), 32 * sizeof(UINT), 0);
            info->LastPresentTime.QuadPart = clock_now();
        }
        ++acquired;
        return texture.CopyTo(resource);
    }
    HRESULT STDMETHODCALLTYPE ReleaseFrame() override { ++released; return S_OK; }

    // Borrowed stack object. Only the three method contracts above are exercised.
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFrameDirtyRects(UINT, RECT*, UINT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFrameMoveRects(UINT, DXGI_OUTDUPL_MOVE_RECT*, UINT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFramePointerShape(UINT, void*, UINT*, DXGI_OUTDUPL_POINTER_SHAPE_INFO*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE MapDesktopSurface(DXGI_MAPPED_RECT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE UnMapDesktopSurface() override { return E_NOTIMPL; }
};

void sample(int fps) {
    SyntheticOutput output;
    output.continuous = true;
    FramePump pump(fps);
    const Tick hz = clock_frequency();
    std::vector<Tick> stamps;
    stamps.reserve(3 * fps);

    auto result = capture_frames(pump, output, {
        [] { return true; },
        [&](const DesktopFrame& frame) {
            require(frame.slot.fps == fps, "wrong target rate");
            stamps.push_back(clock_now());
            if (stamps.back() - stamps.front() >= 2 * hz) pump.stop();
        }
    });

    require(stamps.size() == result.submitted && stamps.size() > 1, "source stalled");
    require(output.released == output.acquired, "unreleased texture");
    std::vector<double> gaps;
    for (size_t i = 1; i < stamps.size(); ++i)
        gaps.push_back((stamps[i] - stamps[i - 1]) * 1000.0 / hz);
    std::sort(gaps.begin(), gaps.end());
    double achieved = (stamps.size() - 1) * double(hz) / (stamps.back() - stamps.front());
    std::cout << "target=" << fps << " handoff=" << achieved
              << " fps count=" << result.submitted << " p95_ms=" << gaps[gaps.size() * 95 / 100]
              << " skipped=" << result.skipped << '\n';
    require(achieved <= fps * 1.01 && achieved >= fps * 0.9, "timer throughput");
}
} // namespace

void desktop_test() {
    for (int fps : {72, 90, 100, 144}) sample(fps);
    SyntheticOutput output;
    FramePump pump(90);
    int submitted = 0, polls = 0;
    auto counts = capture_frames(pump, output, {
        [&] { return ++polls != 1; },
        [&](const DesktopFrame& frame) {
            D3D11_TEXTURE2D_DESC desc{};
            frame.texture.GetDesc(&desc);
            require(desc.Width == 32 && frame.slot.fps == 90, "invalid callback");
            if (++submitted == 2) pump.stop();
            else Sleep(40);
        }
    });
    require(counts.submitted == 2 && counts.busy == 1 && counts.idle == 2 &&
            counts.skipped >= 3 && output.released == 3, "idle / busy / stalled encoder");

    FramePump failure(60);
    try {
        capture_frames(failure, output, {[] { return true; }, [](const DesktopFrame&) {
            throw std::logic_error("consumer failed");
        }});
        throw std::runtime_error("encoder error ignored");
    } catch (const std::logic_error&) {}
    require(output.released == 4 && !failure.set_fps(60), "leaked frame after exception");

    output.lost = true;
    FramePump unplug(60);
    try {
        capture_frames(unplug, output, {[] { return true; }, [](const DesktopFrame&) {}});
        throw std::runtime_error("output loss ignored");
    } catch (const std::system_error& error) {
        require(error.code().value() == int(DXGI_ERROR_ACCESS_LOST), "wrong unplug code");
    }
    require(output.acquired == output.released && !unplug.set_fps(60), "leaked frame on unplug");
}
