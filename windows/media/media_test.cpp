#include "nv12.h"
#include "latest_frame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <iostream>

using namespace sailframe::media;
using Microsoft::WRL::ComPtr;

namespace {
void require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

// Test patterns only: no output enumeration or desktop capture.
struct Pattern {
    static constexpr UINT width = 320, height = 180;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> image;

    bool create(D3D_DRIVER_TYPE type) {
        if (FAILED(D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                     nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)))
            return false;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        check(device->CreateTexture2D(&desc, nullptr, &image), "Test texture");
        return true;
    }

    void fill(UINT left, UINT right) {
        std::vector<UINT> data(width * height, right);
        for (UINT row = 0; row < height; ++row)
            std::fill_n(data.data() + row * width, width / 2, left);
        context->UpdateSubresource(image.Get(), 0, nullptr, data.data(), width * 4, 0);
    }
};

struct Held {
    MiniRtcNativeVideoFrame frame{};

    void retain(const MiniRtcVideoFrame& source) {
        require(source.native_frame && !source.data, "Expected a shared texture");
        frame = *source.native_frame;
        require(frame.type == MiniRtcNativeVideoFrameD3D11Nv12 &&
                frame.struct_size == sizeof(frame) &&
                frame.payload.d3d11_nv12.texture && frame.payload.d3d11_nv12.shared_handle,
                "Incomplete native descriptor");
        frame.retain(frame.owner);
    }
    ~Held() { if (frame.owner) frame.release(frame.owner); }

    std::vector<uint8_t> read() const {
        std::vector<uint8_t> bytes(size_t(frame.width) * frame.height * 3 / 2);
        require(frame.copy_to_nv12(frame.owner, bytes.data(), bytes.size() - 1) < 0,
                "Accepted short buffer");
        require(frame.copy_to_nv12(frame.owner, bytes.data(), bytes.size()) == 0,
                "Could not read retained frame");
        return bytes;
    }
};

bool matches(int n, int expected) { return std::abs(n - expected) <= 3; }

void rotation_test() {
    Pattern p;
    require(p.create(D3D_DRIVER_TYPE_WARP), "No WARP device");
    p.fill(0xffff0000u, 0xffffffffu);
    Nv12 frames(*p.device.Get(), p.height, p.width, DXGI_MODE_ROTATION_ROTATE90);
    frames.update(*p.image.Get());
    const auto& f = frames.frame();
    auto* bytes = reinterpret_cast<const uint8_t*>(f.data);
    const size_t pixels = f.width * f.height;
    require(f.width == p.height && f.height == p.width && bytes && f.size == pixels * 3 / 2 &&
            !f.native_frame, "Packed NV12 geometry");
    require(matches(bytes[0], 81) && matches(bytes[pixels - 1], 235) &&
            matches(bytes[pixels], 90) && matches(bytes[pixels + 1], 240), "Rotated NV12 color");
    Nv12 changed(*p.device.Get(), 960, 540, DXGI_MODE_ROTATION_IDENTITY);
    try {
        changed.update(*p.image.Get());
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("Unexpected display dimensions accepted");
}

void retention_test() {
    Pattern p;
    if (!p.create(D3D_DRIVER_TYPE_HARDWARE)) {
        std::cout << "No hardware device; skipped shared texture test\n";
        return;
    }
    std::array<Held, 3> held;
    {
        Nv12 frames(*p.device.Get(), p.width, p.height, DXGI_MODE_ROTATION_IDENTITY);
        for (auto& item : held) {
            require(frames.available(), "Unused slot unavailable");
            p.fill(&item == held.data() ? 0xffff0000u : 0xff000000u, 0xffffffffu);
            frames.update(*p.image.Get());
            if (!frames.frame().native_frame && &item == held.data()) {
                require(frames.frame().data != nullptr, "Missing CPU fallback");
                std::cout << "No native NV12 video processor; verified CPU fallback\n";
                return;
            }
            item.retain(frames.frame());
        }
        require(!frames.available(), "Producer would overwrite retained textures");
    }

    auto worker = std::async(std::launch::async, [&] { return held.front().read(); });
    const auto copy = held.front().read();
    const auto next = held.back().read();
    auto pixels = p.width * p.height;
    require(copy == worker.get() && matches(copy[0], 81) && matches(copy[pixels - 1], 235) &&
            matches(copy[pixels], 90) && matches(copy[pixels + 1], 240) && matches(next[0], 16),
            "Readback data or color mismatch");
    std::cout << "Native D3D11 NV12, bounded retention and threaded readback passed\n";
}
} // namespace

int main() {
    try {
        require(Nv12::transient_keyed_mutex_result(WAIT_TIMEOUT) &&
                Nv12::transient_keyed_mutex_result(DXGI_ERROR_WAIT_TIMEOUT) &&
                !Nv12::transient_keyed_mutex_result(E_FAIL),
                "keyed-mutex busy must not be classified as permanent GPU failure");
        LatestFrame latest;
        require(!latest.observe(false) && latest.observe(true) && latest.observe(false),
                "Latest image must be reused at the paced rate");
        rotation_test();
        retention_test();
        std::cout << "Synthetic conversion, display change and constant-rate image reuse passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
