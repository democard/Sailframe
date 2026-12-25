#include "audio_capture.h"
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
    void reset() {
        if (frame.owner) frame.release(frame.owner);
        frame = {};
    }
    ~Held() { reset(); }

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

void color_test(Pattern& p, Nv12& frames, Nv12::Update path) {
    // Top-left and bottom-right stay in opposite halves after a 90-degree rotation.
    struct Color { UINT bgra; int y, u, v; };
    const auto check_pair = [&](Color first, Color last, const char* message) {
        p.fill(first.bgra, last.bgra);
        require(frames.update(*p.image.Get()) == path, "Color conversion path changed");
        const auto& frame = frames.frame();
        const size_t pixels = p.width * p.height;
        const size_t size = pixels * 3 / 2;
        std::vector<uint8_t> copy;
        auto* bytes = reinterpret_cast<const uint8_t*>(frame.data);
        if (path == Nv12::Update::gpu) {
            Held held;
            held.retain(frame);
            copy = held.read();
            require(copy.size() == size, "Unexpected NV12 readback size");
            bytes = copy.data();
        }
        require(bytes && frame.size == size &&
                matches(bytes[0], first.y) && matches(bytes[pixels], first.u) &&
                matches(bytes[pixels + 1], first.v) && matches(bytes[pixels - 1], last.y) &&
                matches(bytes[size - 2], last.u) && matches(bytes[size - 1], last.v), message);
    };
    check_pair({0xff0000ffu, 41, 240, 110}, {0xff00ff00u, 145, 54, 34},
               "BT.601 limited blue/green mismatch");
    check_pair({0xff808080u, 126, 128, 128}, {0xff000000u, 16, 128, 128},
               "BT.601 limited gray/black mismatch");
}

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
    color_test(p, frames, Nv12::Update::cpu);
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
                color_test(p, frames, Nv12::Update::cpu);
                std::cout << "No native NV12 video processor; verified CPU fallback\n";
                return;
            }
            item.retain(frames.frame());
            if (&item == held.data()) color_test(p, frames, Nv12::Update::gpu);
        }
        require(!frames.available(), "Producer would overwrite retained textures");
        p.fill(0xff000000u, 0xff000000u);
        require(frames.update(*p.image.Get()) == Nv12::Update::busy, "Full pool was overwritten");
        p.fill(0xffffffffu, 0xffffffffu);
        require(frames.update(*p.image.Get()) == Nv12::Update::busy, "Latest input not deferred");
        held[1].reset();
        require(frames.retry_pending() == Nv12::Update::gpu && !frames.retry_pending(),
                "Deferred desktop image was lost or repeated");
        held[1].retain(frames.frame());
        require(matches(held[1].read().front(), 235), "Retry returned an older desktop image");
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

void busy_slot_test() {
    Pattern p;
    if (!p.create(D3D_DRIVER_TYPE_HARDWARE)) return;
    Nv12 frames(*p.device.Get(), p.width, p.height, DXGI_MODE_ROTATION_IDENTITY);
    p.fill(0xff000000u, 0xffffffffu);
    if (frames.update(*p.image.Get()) != Nv12::Update::gpu) return;
    auto* first = static_cast<ID3D11Texture2D*>(frames.frame().native_frame->payload.d3d11_nv12.texture);
    ComPtr<IDXGIKeyedMutex> key;
    check(first->QueryInterface(IID_PPV_ARGS(&key)), "Test texture mutex");
    require(key->AcquireSync(0, 1000) == S_OK && key->ReleaseSync(1) == S_OK,
            "Could not make the first key unavailable");
    require(frames.update(*p.image.Get()) == Nv12::Update::gpu &&
            frames.frame().native_frame->payload.d3d11_nv12.texture != first &&
            !frames.retry_pending(), "Busy first key blocked an available surface");
    require(key->AcquireSync(1, 1000) == S_OK && key->ReleaseSync(0) == S_OK,
            "Could not restore test texture key");
}

void static_readback_test() {
    Pattern p;
    if (!p.create(D3D_DRIVER_TYPE_HARDWARE)) return;
    Nv12 frames(*p.device.Get(), p.width, p.height, DXGI_MODE_ROTATION_IDENTITY);
    p.fill(0xffff0000u, 0xffffffffu);
    if (frames.update(*p.image.Get()) != Nv12::Update::gpu) return;
    Held held;
    held.retain(frames.frame());
    auto* first = static_cast<ID3D11Texture2D*>(held.frame.payload.d3d11_nv12.texture);
    ComPtr<IDXGIKeyedMutex> key;
    check(first->QueryInterface(IID_PPV_ARGS(&key)), "Readback test mutex");
    auto pixels = held.read();
    require(matches(pixels.front(), 81), "Expected a red source");
    require(key->AcquireSync(0, 1000) == S_OK && key->ReleaseSync(1) == S_OK,
            "Could not isolate cached readback");
    require(held.read() == pixels && !frames.retry_pending(),
            "Repeated read reacquired the shared texture");
    require(key->AcquireSync(1, 1000) == S_OK && key->ReleaseSync(0) == S_OK,
            "Could not restore cached texture key");
    held.reset();
    p.fill(0xff000000u, 0xffffffffu);
    require(frames.update(*p.image.Get()) == Nv12::Update::gpu &&
            frames.frame().native_frame->payload.d3d11_nv12.texture == first,
            "Readback test needs slot reuse");
    held.retain(frames.frame());
    require(key->AcquireSync(0, 1000) == S_OK && key->ReleaseSync(1) == S_OK,
            "Could not simulate a busy reader key");
    require(held.frame.copy_to_nv12(held.frame.owner, pixels.data(), pixels.size()) < 0,
            "Rewritten slot returned stale pixels");
    require(frames.retry_pending() == Nv12::Update::gpu && !frames.retry_pending(),
            "No recovery without another desktop present");
    Held recovered;
    recovered.retain(frames.frame());
    require(matches(recovered.read().front(), 16) && frames.stats().gpu_failures == 0,
            "Recover the new black image without disabling GPU conversion");
    require(key->AcquireSync(1, 1000) == S_OK && key->ReleaseSync(0) == S_OK,
            "Could not restore the busy reader key");
    require(matches(held.read().front(), 16), "Slot reuse did not invalidate staging");
}

void audio_mix_test() {
    std::vector<int16_t> out;
    // 48 kHz stereo -> mono average at 48 kHz (480 frames => 480 samples).
    std::vector<float> stereo48(480 * 2, 0.0f);
    for (size_t i = 0; i < 480; ++i) {
        stereo48[i * 2] = 0.5f;
        stereo48[i * 2 + 1] = -0.1f; // avg = 0.2f
    }
    mix_to_mono_int16_48k(stereo48.data(), 480, 2, 48000, out);
    require(out.size() == 480 && std::abs(out[0] - 6553) <= 2, "48kHz stereo downmix accuracy");

    // 44.1 kHz stereo 441 frames -> resampled ~480 samples at 48 kHz.
    out.clear();
    std::vector<int16_t> stereo44(441 * 2, 16384);
    mix_int16_to_mono_48k(stereo44.data(), 441, 2, 44100, out);
    require(out.size() == 480 && std::abs(out[0] - 16384) <= 8 && std::abs(out.back() - 16384) <= 8,
            "44.1kHz int16 resampling to 48kHz mono");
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
        CaptureStall stall(5000);
        require(!stall.blocked(0) && !stall.blocked(4999), "early first-frame timeout");
        stall.submitted();
        require(!stall.blocked(60000), "late single busy slot stopped capture");
        stall.submitted();
        require(!stall.blocked(90000) && !stall.blocked(94999) && stall.blocked(95000),
                "continuous capture stall must time out");
        rotation_test();
        retention_test();
        busy_slot_test();
        static_readback_test();
        audio_mix_test();
        std::cout << "Synthetic conversion, display change and constant-rate image reuse passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
