#include "nv12.h"

#include <d3d10.h>
#include <libyuv.h>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>

namespace sailframe::media {
using Microsoft::WRL::ComPtr;

namespace {
ComPtr<ID3D11Texture2D> staging_copy(ID3D11Texture2D& source) {
    D3D11_TEXTURE2D_DESC desc{};
    source.GetDesc(&desc);
    desc.BindFlags = desc.MiscFlags = 0;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Device> device;
    source.GetDevice(&device);
    ComPtr<ID3D11Texture2D> texture;
    check(device->CreateTexture2D(&desc, nullptr, &texture), "Staging texture");
    return texture;
}

struct Mapped {
    ID3D11DeviceContext& context;
    ID3D11Texture2D& texture;
    D3D11_MAPPED_SUBRESOURCE data{};

    Mapped(ID3D11DeviceContext& ctx, ID3D11Texture2D& src) : context(ctx), texture(src) {
        check(context.Map(&texture, 0, D3D11_MAP_READ, 0, &data), "Map texture");
    }
    ~Mapped() { context.Unmap(&texture, 0); }
};

// One reference belongs to the capture pool. Retained textures survive the
// session if an asynchronous encoder is still using them.
class Surface final {
public:
    MiniRtcNativeVideoFrame frame{};
    ComPtr<ID3D11VideoProcessorOutputView> output;
    ComPtr<IDXGIKeyedMutex> key;
    enum class ReadState { ok, retry, failed };
    std::atomic<ReadState> read_state{ReadState::ok};

    Surface(ID3D11Device& device, ID3D11VideoDevice& video,
            ID3D11VideoProcessorEnumerator& formats, D3D11_TEXTURE2D_DESC desc) {
        desc.Format = DXGI_FORMAT_NV12;
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        check(device.CreateTexture2D(&desc, nullptr, &texture_), "Shared NV12");
        check(texture_.As(&key), "NV12 mutex");
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC view{};
        view.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        check(video.CreateVideoProcessorOutputView(texture_.Get(), &formats, &view, &output),
              "NV12 output view");
        ComPtr<IDXGIResource> resource;
        check(texture_.As(&resource), "NV12 resource");
        auto& payload = frame.payload.d3d11_nv12;
        check(resource->GetSharedHandle(&payload.shared_handle), "NV12 handle");
        payload.texture = texture_.Get();
        frame.struct_size = sizeof(frame);
        frame.type = MiniRtcNativeVideoFrameD3D11Nv12;
        frame.width = desc.Width;
        frame.height = desc.Height;
        frame.owner = this;
        frame.retain = [](void* p) { static_cast<Surface*>(p)->AddRef(); };
        frame.release = [](void* p) { static_cast<Surface*>(p)->Release(); };
        frame.copy_to_nv12 = [](void* p, uint8_t* dest, size_t bytes) {
            auto& surface = *static_cast<Surface*>(p);
            const auto size = size_t(surface.frame.width) * surface.frame.height * 3 / 2;
            if (!dest || bytes < size) return -1;
            try {
                return surface.read(dest);
            } catch (...) {
                surface.read_state = ReadState::failed;
                return -1;
            }
        };
    }

    ULONG AddRef() { return ++refs_; }
    ULONG Release() {
        const auto remaining = --refs_;
        if (!remaining) delete this;
        return remaining;
    }
    bool available() const { return refs_ == 1; }

    // Only the pool owns this slot when it is rewritten. Retained readers
    // keep the old pixels immutable until their last release.
    void begin_write() {
        staged_ = false;
        read_state = ReadState::ok;
    }

private:
    // Scaling and software codecs can request a packed copy from a worker.
    int read(uint8_t* dest) {
        std::lock_guard lock(read_mutex_);
        if (!staging_) staging_ = staging_copy(*texture_.Get());
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        texture_->GetDevice(&device);
        device->GetImmediateContext(&context);
        if (!staged_) {
            const auto acquired = key->AcquireSync(0, 100);
            if (acquired != S_OK) {
                read_state = Nv12::transient_keyed_mutex_result(acquired)
                    ? ReadState::retry : ReadState::failed;
                return -1;
            }
            context->CopyResource(staging_.Get(), texture_.Get());
            check(key->ReleaseSync(0), "NV12 read release");
        }
        Mapped map(*context.Get(), *staging_.Get());
        const auto* y = static_cast<const uint8_t*>(map.data.pData);
        const auto pitch = map.data.RowPitch;
        const auto w = frame.width, h = frame.height;
        const int result = libyuv::NV12Copy(y, pitch, y + size_t(pitch) * h, pitch,
                                             dest, w, dest + size_t(w) * h, w, w, h);
        staged_ = result == 0;
        read_state = staged_ ? ReadState::ok : ReadState::failed;
        return result;
    }

    std::atomic<unsigned> refs_{1};
    std::mutex read_mutex_;
    bool staged_ = false;
    ComPtr<ID3D11Texture2D> texture_, staging_;
};

libyuv::RotationMode angle(DXGI_MODE_ROTATION rotation) {
    switch (rotation) {
    case DXGI_MODE_ROTATION_ROTATE90: return libyuv::kRotate90;
    case DXGI_MODE_ROTATION_ROTATE180: return libyuv::kRotate180;
    case DXGI_MODE_ROTATION_ROTATE270: return libyuv::kRotate270;
    default: return libyuv::kRotate0;
    }
}
} // namespace

struct Nv12::Processor {
    struct Conversion {
        enum class State { ready, busy, failed } state = State::failed;
        const MiniRtcNativeVideoFrame* frame = nullptr;
        HRESULT error = E_FAIL;
        std::uint64_t call_us = 0;
    };
    ComPtr<ID3D11VideoContext> video;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<ID3D11Texture2D> source;
    bool pending = false;
    ComPtr<ID3D11VideoProcessorInputView> input;
    std::array<ComPtr<Surface>, 3> slots;
    Surface* latest = nullptr; // Owned by slots.

    Processor(ID3D11Device& device, ID3D11DeviceContext& context, UINT width, UINT height) {
        ComPtr<ID3D10Multithread> protection;
        check(context.QueryInterface(IID_PPV_ARGS(&protection)), "D3D thread safety");
        protection->SetMultithreadProtected(TRUE);
        check(context.QueryInterface(IID_PPV_ARGS(&video)), "Video context");
        ComPtr<ID3D11VideoDevice> hardware;
        check(device.QueryInterface(IID_PPV_ARGS(&hardware)), "Video device");

        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
        content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        content.InputWidth = content.OutputWidth = width;
        content.InputHeight = content.OutputHeight = height;
        content.InputFrameRate = content.OutputFrameRate = {60, 1};
        content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        ComPtr<ID3D11VideoProcessorEnumerator> formats;
        check(hardware->CreateVideoProcessorEnumerator(&content, &formats), "Video formats");
        check(hardware->CreateVideoProcessor(formats.Get(), 0, &processor), "Video processor");

        // RGB full range -> BT.601 limited, matching MiniRTC's packed NV12.
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb{}, yuv{};
        rgb.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        yuv.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        video->VideoProcessorSetStreamColorSpace(processor.Get(), 0, &rgb);
        video->VideoProcessorSetOutputColorSpace(processor.Get(), &yuv);
        video->VideoProcessorSetStreamFrameFormat(processor.Get(), 0, content.InputFrameFormat);
        video->VideoProcessorSetStreamAutoProcessingMode(processor.Get(), 0, FALSE);

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        check(device.CreateTexture2D(&desc, nullptr, &source), "BGRA texture");
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC view{};
        view.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        check(hardware->CreateVideoProcessorInputView(source.Get(), formats.Get(), &view, &input),
              "BGRA input view");
        for (auto& slot : slots)
            slot.Attach(new Surface(device, *hardware.Get(), *formats.Get(), desc));
    }

    Surface* available() const {
        for (auto& slot : slots) if (slot->available()) return slot.Get();
        return nullptr;
    }

    Conversion convert(ID3D11DeviceContext& context, ID3D11Texture2D& desktop) {
        const auto started = std::chrono::steady_clock::now();
        for (const auto& candidate : slots)
            if (candidate->read_state == Surface::ReadState::failed)
                return {Conversion::State::failed, nullptr, E_FAIL, 0};
        // The capture surface expires after this call. Keep just the newest
        // image in our existing BGRA input, even if all NV12 slots are busy.
        if (source.Get() != &desktop) context.CopyResource(source.Get(), &desktop);
        Surface* slot = nullptr;
        for (const auto& candidate : slots) {
            if (!candidate->available()) continue;
            const HRESULT acquired = candidate->key->AcquireSync(0, 0);
            if (Nv12::transient_keyed_mutex_result(acquired)) continue;
            if (acquired != S_OK) return {Conversion::State::failed, nullptr, acquired, 0};
            slot = candidate.Get();
            break;
        }
        pending = !slot;
        if (pending) return {Conversion::State::busy, nullptr, S_FALSE, 0};
        slot->begin_write();
        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = input.Get();
        const HRESULT blt = video->VideoProcessorBlt(processor.Get(), slot->output.Get(), 0, 1, &stream);
        const HRESULT released = slot->key->ReleaseSync(0);
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - started).count();
        if (FAILED(released)) return {Conversion::State::failed, nullptr, released,
                                      static_cast<std::uint64_t>(elapsed)};
        if (FAILED(blt)) return {Conversion::State::failed, nullptr, blt,
                                 static_cast<std::uint64_t>(elapsed)};
        latest = slot;
        return {Conversion::State::ready, &slot->frame, S_OK, static_cast<std::uint64_t>(elapsed)};
    }
};

Nv12::Nv12(ID3D11Device& device, UINT width, UINT height, DXGI_MODE_ROTATION rotation)
    : rotation_(rotation), width_(width), height_(height) {
    if (width < 2 || height < 2) throw std::invalid_argument("Empty desktop");
    device.GetImmediateContext(&context_);
    latest_.width = width & ~1u;
    latest_.height = height & ~1u;
    latest_.size = size_t(latest_.width) * latest_.height * 3 / 2;
    if (angle(rotation) == libyuv::kRotate0 && !((width | height) & 1)) {
        try {
            gpu_ = std::make_unique<Processor>(device, *context_.Get(), width, height);
        } catch (const std::system_error& error) {
            // Missing video processing or shared NV12 support: read BGRA instead.
            stats_.fallback_reason = "gpu_init_failure";
            stats_.fallback_hr = error.code().value();
            check(device.GetDeviceRemovedReason(), "Capture device lost");
        }
    } else {
        stats_.fallback_reason = "rotation_or_odd_size";
    }
}

Nv12::~Nv12() = default;

bool Nv12::available() const {
    return !gpu_ || gpu_->available() ||
           (gpu_->latest && gpu_->latest->read_state == Surface::ReadState::failed);
}

bool Nv12::transient_keyed_mutex_result(HRESULT hr) {
    return hr == static_cast<HRESULT>(WAIT_TIMEOUT) || hr == DXGI_ERROR_WAIT_TIMEOUT;
}

std::optional<Nv12::Update> Nv12::retry_pending() {
    if (!gpu_) return std::nullopt;
    // Recover even if no more presents arrive. A busy key gets another
    // surface; a hard readback failure uses the same BGRA image on CPU.
    if (!gpu_->pending && (!gpu_->latest || gpu_->latest->read_state == Surface::ReadState::ok))
        return std::nullopt;
    auto source = gpu_->source; // Keep it alive if update switches to CPU.
    return update(*source.Get());
}

Nv12::Update Nv12::update(ID3D11Texture2D& desktop) {
    D3D11_TEXTURE2D_DESC desc{};
    desktop.GetDesc(&desc);
    auto rotation = angle(rotation_);
    const bool swap = rotation == libyuv::kRotate90 || rotation == libyuv::kRotate270;
    if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM ||
        desc.Width != (swap ? height_ : width_) || desc.Height != (swap ? width_ : height_))
        throw std::runtime_error("Unexpected desktop mode");

    if (gpu_) {
        const auto converted = gpu_->convert(*context_.Get(), desktop);
        if (converted.state == Processor::Conversion::State::ready) {
            latest_.native_frame = converted.frame;
            ++stats_.gpu_frames;
            stats_.gpu_call_us += converted.call_us;
            ++stats_.updates;
            return Update::gpu;
        }
        if (converted.state == Processor::Conversion::State::busy) {
            ++stats_.gpu_busy;
            return Update::busy;
        }
        ++stats_.gpu_failures;
        stats_.fallback_hr = converted.error;
        stats_.fallback_reason = "gpu_convert_failure";
        gpu_.reset();
    }

    latest_.native_frame = nullptr;
    const auto cpu_started = std::chrono::steady_clock::now();
    if (!staging_) staging_ = staging_copy(desktop);
    context_->CopyResource(staging_.Get(), &desktop);
    Mapped map(*context_.Get(), *staging_.Get());
    const auto* pixels = static_cast<const uint8_t*>(map.data.pData);
    int stride = map.data.RowPitch;
    if (rotation != libyuv::kRotate0) {
        rotated_.resize(size_t(width_) * height_ * 4);
        if (libyuv::ARGBRotate(pixels, stride, rotated_.data(), width_ * 4,
                               desc.Width, desc.Height, rotation) != 0)
            throw std::runtime_error("Desktop rotation failed");
        pixels = rotated_.data();
        stride = width_ * 4;
    }
    packed_.resize(latest_.size);
    int w = latest_.width, h = latest_.height;
    if (libyuv::ARGBToNV12(pixels, stride, packed_.data(), w, packed_.data() + w * h, w, w, h))
        throw std::runtime_error("BGRA to NV12 failed");
    latest_.data = reinterpret_cast<const char*>(packed_.data());
    stats_.cpu_convert_us += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - cpu_started).count());
    ++stats_.cpu_frames;
    ++stats_.updates;
    return Update::cpu;
}

} // namespace sailframe::media

