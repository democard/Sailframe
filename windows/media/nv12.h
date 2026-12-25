#pragma once

#include <d3d11.h>
#include <minirtc.h>
#include <wrl/client.h>
#include <memory>
#include <optional>
#include <system_error>
#include <vector>

namespace sailframe::media {
inline void check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) throw std::system_error(static_cast<int>(hr), std::system_category(), operation);
}

// The producer keeps only the latest image. MiniRTC may retain native
// textures past submit(); CPU bytes are borrowed only until submit returns.
class Nv12 final {
public:
    enum class Update { gpu, cpu, busy };
    struct Stats {
        std::uint64_t gpu_frames{}, gpu_busy{}, gpu_failures{}, cpu_frames{};
        std::uint64_t gpu_call_us{}, cpu_convert_us{};
        std::uint64_t updates{};
        long fallback_hr{};
        const char* fallback_reason = "none";
    };

    Nv12(ID3D11Device&, UINT width, UINT height, DXGI_MODE_ROTATION);
    ~Nv12();
    bool available() const;
    Update update(ID3D11Texture2D&);
    std::optional<Update> retry_pending();
    Stats stats() const { return stats_; }
    static bool transient_keyed_mutex_result(HRESULT hr);
    const MiniRtcVideoFrame& frame() const { return latest_; }

private:
    struct Processor;
    std::unique_ptr<Processor> gpu_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging_;
    std::vector<uint8_t> rotated_, packed_;
    DXGI_MODE_ROTATION rotation_;
    UINT width_, height_;
    MiniRtcVideoFrame latest_{};
    Stats stats_{};
};
} // namespace sailframe::media
