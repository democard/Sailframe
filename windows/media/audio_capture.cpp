#include "audio_capture.h"
#include "host/network_guard.h"

#include <windows.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>

#if __has_include(<audioclientactivationparams.h>)
#include <audioclientactivationparams.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK
#define VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK L"VAD\\Process_Loopback"
typedef enum PROCESS_LOOPBACK_MODE {
    PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE = 0,
    PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE = 1
} PROCESS_LOOPBACK_MODE;
typedef struct AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS {
    DWORD TargetProcessId;
    PROCESS_LOOPBACK_MODE ProcessLoopbackMode;
} AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS;
typedef enum AUDIOCLIENT_ACTIVATION_TYPE {
    AUDIOCLIENT_ACTIVATION_TYPE_DEFAULT = 0,
    AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK = 1
} AUDIOCLIENT_ACTIVATION_TYPE;
typedef struct AUDIOCLIENT_ACTIVATION_PARAMS {
    AUDIOCLIENT_ACTIVATION_TYPE ActivationType;
    union {
        AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS ProcessLoopbackParams;
    };
} AUDIOCLIENT_ACTIVATION_PARAMS;
#endif

namespace sailframe::media {
namespace {
using Microsoft::WRL::ComPtr;

constexpr int kTargetRate = 48000;
constexpr size_t kChunkSamples = 480; // 10 ms at 48 kHz mono (960 bytes).

const PROPERTYKEY kFriendlyNameKey = {
    {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}},
    14
};

const CLSID kClsidPolicyConfig = {
    0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}
};
const IID kIidPolicyConfig = {
    0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8}
};

struct IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, BOOL, const PROPERTYKEY*, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, BOOL, const PROPERTYKEY*, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR wszDeviceId, ERole eRole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

struct CoTaskMemFreeDeleter {
    void operator()(void* ptr) const noexcept {
        if (ptr) CoTaskMemFree(ptr);
    }
};
using UniqueCoStr = std::unique_ptr<wchar_t, CoTaskMemFreeDeleter>;
using UniqueWaveFmt = std::unique_ptr<WAVEFORMATEX, CoTaskMemFreeDeleter>;

int16_t clamp_pcm16(float sample) {
    const float scaled = std::clamp(sample, -1.0f, 1.0f) * 32767.0f;
    return static_cast<int16_t>(std::lrintf(scaled));
}

std::wstring lowercase(std::wstring text) {
    for (wchar_t& ch : text) ch = static_cast<wchar_t>(std::towlower(ch));
    return text;
}

bool is_virtual_audio_sink(const std::wstring& name) {
    const std::wstring lower = lowercase(name);
    for (const wchar_t* hint : {L"vb-audio virtual cable", L"cable input",
                                L"steam streaming", L"virtual audio"}) {
        if (lower.find(hint) != std::wstring::npos) return true;
    }
    return false;
}

bool set_default_render_endpoint(const std::wstring& device_id) {
    if (device_id.empty()) return false;
    ComPtr<IPolicyConfig> policy;
    if (FAILED(CoCreateInstance(kClsidPolicyConfig, nullptr, CLSCTX_ALL,
                                kIidPolicyConfig, reinterpret_cast<void**>(policy.GetAddressOf()))) ||
        !policy) {
        return false;
    }
    const HRESULT hr0 = policy->SetDefaultEndpoint(device_id.c_str(), eConsole);
    const HRESULT hr1 = policy->SetDefaultEndpoint(device_id.c_str(), eMultimedia);
    return SUCCEEDED(hr0) && SUCCEEDED(hr1);
}

std::wstring default_render_id(IMMDeviceEnumerator* enumerator) {
    if (!enumerator) return {};
    ComPtr<IMMDevice> device;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) || !device) {
        return {};
    }
    LPWSTR raw_id = nullptr;
    if (FAILED(device->GetId(&raw_id)) || !raw_id) return {};
    UniqueCoStr holder(raw_id);
    return raw_id;
}

std::wstring find_virtual_sink_id(IMMDeviceEnumerator* enumerator) {
    if (!enumerator) return {};
    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection)) || !collection) {
        return {};
    }
    UINT count = 0;
    if (FAILED(collection->GetCount(&count))) return {};
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        if (FAILED(collection->Item(i, &device)) || !device) continue;
        ComPtr<IPropertyStore> props;
        if (FAILED(device->OpenPropertyStore(STGM_READ, &props)) || !props) continue;
        PROPVARIANT var{};
        PropVariantInit(&var);
        std::wstring friendly;
        if (SUCCEEDED(props->GetValue(kFriendlyNameKey, &var)) &&
            var.vt == VT_LPWSTR && var.pwszVal) {
            friendly = var.pwszVal;
        }
        PropVariantClear(&var);
        if (!is_virtual_audio_sink(friendly)) continue;

        LPWSTR raw_id = nullptr;
        if (SUCCEEDED(device->GetId(&raw_id)) && raw_id) {
            UniqueCoStr holder(raw_id);
            return raw_id;
        }
    }
    return {};
}

class ActivationWaiter final : public IActivateAudioInterfaceCompletionHandler, public IAgileObject {
public:
    ActivationWaiter() : event_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~ActivationWaiter() { if (event_) CloseHandle(event_); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
            *object = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
            AddRef();
            return S_OK;
        }
        if (riid == __uuidof(IAgileObject)) {
            *object = static_cast<IAgileObject*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs_;
        if (left == 0) delete this;
        return left;
    }

    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
        if (op) {
            HRESULT hr_activate = E_FAIL;
            ComPtr<IUnknown> unk;
            if (SUCCEEDED(op->GetActivateResult(&hr_activate, &unk)) && SUCCEEDED(hr_activate) && unk) {
                unk.As(&client_);
                result_ = client_ ? S_OK : E_NOINTERFACE;
            } else {
                result_ = FAILED(hr_activate) ? hr_activate : E_FAIL;
            }
        }
        if (event_) SetEvent(event_);
        return S_OK;
    }

    bool wait(DWORD timeout_ms, ComPtr<IAudioClient>& out_client) {
        if (!event_ || WaitForSingleObject(event_, timeout_ms) != WAIT_OBJECT_0) return false;
        if (FAILED(result_) || !client_) return false;
        out_client = client_;
        return true;
    }

private:
    std::atomic<ULONG> refs_{1};
    HANDLE event_ = nullptr;
    HRESULT result_ = E_FAIL;
    ComPtr<IAudioClient> client_;
};

bool activate_process_loopback_client(ComPtr<IAudioClient>& out_client) {
    HMODULE mmdev = LoadLibraryW(L"mmdevapi.dll");
    if (!mmdev) return false;
    using ActivateFn = HRESULT(WINAPI*)(LPCWSTR, REFIID, PROPVARIANT*,
                                        IActivateAudioInterfaceCompletionHandler*,
                                        IActivateAudioInterfaceAsyncOperation**);
    auto activate = reinterpret_cast<ActivateFn>(
        GetProcAddress(mmdev, "ActivateAudioInterfaceAsync"));
    if (!activate) {
        FreeLibrary(mmdev);
        return false;
    }

    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = GetCurrentProcessId();
    params.ProcessLoopbackParams.ProcessLoopbackMode =
        PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;

    PROPVARIANT prop{};
    PropVariantInit(&prop);
    prop.vt = VT_BLOB;
    prop.blob.cbSize = sizeof(params);
    prop.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    ComPtr<ActivationWaiter> waiter(new (std::nothrow) ActivationWaiter());
    if (!waiter) {
        FreeLibrary(mmdev);
        return false;
    }
    ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    const HRESULT hr = activate(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
                                __uuidof(IAudioClient), &prop, waiter.Get(), &op);
    const bool ok = SUCCEEDED(hr) && waiter->wait(2000, out_client);
    FreeLibrary(mmdev);
    return ok;
}

class HostMuteScope final {
public:
    ~HostMuteScope() { restore(); }

    void restore() {
        if (!original_default_id_.empty()) {
            set_default_render_endpoint(original_default_id_);
            original_default_id_.clear();
        }
        if (muted_endpoint_) {
            if (!was_muted_) muted_endpoint_->SetMute(FALSE, nullptr);
            muted_endpoint_.Reset();
        }
        was_muted_ = FALSE;
        using_virtual_sink_ = false;
        capture_device_id_.clear();
    }

    bool configure(IMMDeviceEnumerator* enumerator, bool want_mute, bool& use_process_loopback) {
        restore();
        use_process_loopback = false;
        if (!want_mute) return true;

        const std::wstring current_id = default_render_id(enumerator);
        const std::wstring virtual_id = find_virtual_sink_id(enumerator);
        if (!virtual_id.empty() && !current_id.empty()) {
            if (_wcsicmp(virtual_id.c_str(), current_id.c_str()) == 0 ||
                set_default_render_endpoint(virtual_id)) {
                if (_wcsicmp(virtual_id.c_str(), current_id.c_str()) != 0) {
                    original_default_id_ = current_id;
                }
                capture_device_id_ = virtual_id;
                using_virtual_sink_ = true;
                return true;
            }
        }

        // Fallback: Process Loopback + physical endpoint mute with RAII unmute.
        ComPtr<IMMDevice> device;
        if (enumerator &&
            SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) && device) {
            ComPtr<IAudioEndpointVolume> vol;
            if (SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL,
                                           nullptr, reinterpret_cast<void**>(vol.GetAddressOf()))) &&
                vol) {
                BOOL prev = FALSE;
                if (SUCCEEDED(vol->GetMute(&prev))) {
                    was_muted_ = prev;
                    if (!prev) vol->SetMute(TRUE, nullptr);
                    muted_endpoint_ = vol;
                }
            }
        }
        use_process_loopback = true;
        return true;
    }

    const std::wstring& capture_device_id() const { return capture_device_id_; }
    bool using_virtual_sink() const { return using_virtual_sink_; }

private:
    std::wstring original_default_id_;
    std::wstring capture_device_id_;
    ComPtr<IAudioEndpointVolume> muted_endpoint_;
    BOOL was_muted_ = FALSE;
    bool using_virtual_sink_ = false;
};

enum class SampleKind { Float32, Pcm16 };

SampleKind inspect_format(const WAVEFORMATEX* fmt) {
    if (!fmt) return SampleKind::Float32;
    if (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && fmt->wBitsPerSample == 32) {
        return SampleKind::Float32;
    }
    if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        fmt->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(fmt);
        if (ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT && fmt->wBitsPerSample == 32) {
            return SampleKind::Float32;
        }
    }
    if ((fmt->wFormatTag == WAVE_FORMAT_PCM || fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE) &&
        fmt->wBitsPerSample == 16) {
        return SampleKind::Pcm16;
    }
    return SampleKind::Float32;
}
} // namespace

void mix_to_mono_int16_48k(const float* interleaved, size_t frames, int channels,
                            int sample_rate, std::vector<int16_t>& out) {
    if (!interleaved || frames == 0 || channels <= 0 || sample_rate <= 0) return;

    const float inv_ch = 1.0f / static_cast<float>(channels);
    if (sample_rate == kTargetRate) {
        out.reserve(out.size() + frames);
        for (size_t i = 0; i < frames; ++i) {
            float sum = 0.0f;
            const size_t base = i * static_cast<size_t>(channels);
            for (int c = 0; c < channels; ++c) {
                sum += interleaved[base + static_cast<size_t>(c)];
            }
            out.push_back(clamp_pcm16(sum * inv_ch));
        }
        return;
    }

    thread_local std::vector<float> mono;
    mono.resize(frames);
    for (size_t i = 0; i < frames; ++i) {
        float sum = 0.0f;
        const size_t base = i * static_cast<size_t>(channels);
        for (int c = 0; c < channels; ++c) {
            sum += interleaved[base + static_cast<size_t>(c)];
        }
        mono[i] = sum * inv_ch;
    }

    const size_t out_frames = std::max<size_t>(
        1, static_cast<size_t>(std::llround(
               static_cast<double>(frames) * kTargetRate / static_cast<double>(sample_rate))));
    out.reserve(out.size() + out_frames);
    const double step = static_cast<double>(sample_rate) / static_cast<double>(kTargetRate);
    for (size_t i = 0; i < out_frames; ++i) {
        const double pos = static_cast<double>(i) * step;
        const size_t i0 = std::min(static_cast<size_t>(pos), frames - 1);
        const size_t i1 = std::min(i0 + 1, frames - 1);
        const double frac = pos - static_cast<double>(i0);
        const float value = static_cast<float>((1.0 - frac) * mono[i0] + frac * mono[i1]);
        out.push_back(clamp_pcm16(value));
    }
}

void mix_int16_to_mono_48k(const int16_t* interleaved, size_t frames, int channels,
                           int sample_rate, std::vector<int16_t>& out) {
    if (!interleaved || frames == 0 || channels <= 0 || sample_rate <= 0) return;
    const float inv_ch = 1.0f / (static_cast<float>(channels) * 32768.0f);
    if (sample_rate == kTargetRate) {
        out.reserve(out.size() + frames);
        for (size_t i = 0; i < frames; ++i) {
            float sum = 0.0f;
            const size_t base = i * static_cast<size_t>(channels);
            for (int c = 0; c < channels; ++c) {
                sum += static_cast<float>(interleaved[base + static_cast<size_t>(c)]);
            }
            out.push_back(clamp_pcm16(sum * inv_ch));
        }
        return;
    }

    thread_local std::vector<float> mono;
    mono.resize(frames);
    for (size_t i = 0; i < frames; ++i) {
        float sum = 0.0f;
        const size_t base = i * static_cast<size_t>(channels);
        for (int c = 0; c < channels; ++c) {
            sum += static_cast<float>(interleaved[base + static_cast<size_t>(c)]);
        }
        mono[i] = sum * inv_ch;
    }

    const size_t out_frames = std::max<size_t>(
        1, static_cast<size_t>(std::llround(
               static_cast<double>(frames) * kTargetRate / static_cast<double>(sample_rate))));
    out.reserve(out.size() + out_frames);
    const double step = static_cast<double>(sample_rate) / static_cast<double>(kTargetRate);
    for (size_t i = 0; i < out_frames; ++i) {
        const double pos = static_cast<double>(i) * step;
        const size_t i0 = std::min(static_cast<size_t>(pos), frames - 1);
        const size_t i1 = std::min(i0 + 1, frames - 1);
        const double frac = pos - static_cast<double>(i0);
        const float value = static_cast<float>((1.0 - frac) * mono[i0] + frac * mono[i1]);
        out.push_back(clamp_pcm16(value));
    }
}

struct AudioCapture::Impl {
    Send send;
    std::mutex mutex;
    std::condition_variable cv;
    bool stopping = false;
    bool streaming_flag = true;
    bool host_muted_flag = true;
    bool reconfigure = true;
    std::atomic<uint64_t> chunks{0};
    std::atomic<uint64_t> silent_packets{0};
    std::atomic<uint64_t> discontinuities{0};
    std::atomic<uint64_t> timestamp_errors{0};
    std::atomic<uint64_t> reconfigs{0};
    std::atomic<uint64_t> max_nonsilent_gap_ms{0};
    std::thread worker;

    explicit Impl(Send cb) : send(std::move(cb)) {
        worker = std::thread([this] { run(); });
    }

    ~Impl() { stop(); }

    void stop() {
        {
            std::lock_guard lock(mutex);
            if (stopping) {
                if (worker.joinable()) worker.join();
                return;
            }
            stopping = true;
            streaming_flag = false;
            host_muted_flag = false;
            reconfigure = true;
        }
        cv.notify_all();
        if (worker.joinable()) worker.join();
    }

    void run() {
        const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MmcssThreadGuard mmcss(L"Pro Audio");

        std::vector<int16_t> fifo;
        fifo.reserve(kChunkSamples * 4);
        size_t fifo_head = 0;
        HostMuteScope mute_scope;

        ComPtr<IMMDeviceEnumerator> enumerator;
        if (SUCCEEDED(com_hr) || com_hr == RPC_E_CHANGED_MODE) {
            CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                             __uuidof(IMMDeviceEnumerator),
                             reinterpret_cast<void**>(enumerator.GetAddressOf()));
        }

        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> capture;
        SampleKind kind = SampleKind::Float32;
        int channels = 2;
        int sample_rate = kTargetRate;
        bool active_process_loopback = false;

        bool has_last_nonsilent = false;
        auto last_nonsilent_time = std::chrono::steady_clock::now();
        bool saw_active_client = false;
        bool chunk_has_silent = false;
        auto record_gap = [&](uint64_t ms) {
            uint64_t cur = max_nonsilent_gap_ms.load(std::memory_order_relaxed);
            while (ms > cur && !max_nonsilent_gap_ms.compare_exchange_weak(
                                   cur, ms, std::memory_order_relaxed)) {}
        };

        auto teardown_client = [&] {
            if (client) client->Stop();
            capture.Reset();
            client.Reset();
            fifo.clear();
            fifo_head = 0;
            active_process_loopback = false;
            has_last_nonsilent = false;
            chunk_has_silent = false;
        };

        auto open_client = [&](bool mute) -> bool {
            teardown_client();
            bool want_process_loopback = false;
            mute_scope.configure(enumerator.Get(), mute, want_process_loopback);

            UniqueWaveFmt mix_fmt;
            WAVEFORMATEX custom_fmt{};
            custom_fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            custom_fmt.nChannels = 2;
            custom_fmt.nSamplesPerSec = kTargetRate;
            custom_fmt.wBitsPerSample = 32;
            custom_fmt.nBlockAlign = 8;
            custom_fmt.nAvgBytesPerSec = kTargetRate * 8;
            const WAVEFORMATEX* use_fmt = &custom_fmt;

            if (want_process_loopback && activate_process_loopback_client(client)) {
                active_process_loopback = true;
            } else {
                if (want_process_loopback) {
                    // Process loopback unavailable; physical mute stays scoped, standard
                    // loopback avoids crashing.
                }
                if (!enumerator) return false;
                ComPtr<IMMDevice> device;
                if (!mute_scope.capture_device_id().empty()) {
                    if (FAILED(enumerator->GetDevice(mute_scope.capture_device_id().c_str(), &device))) {
                        device.Reset();
                    }
                }
                if (!device &&
                    FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) {
                    return false;
                }
                if (!device ||
                    FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                            reinterpret_cast<void**>(client.GetAddressOf()))) ||
                    !client) {
                    return false;
                }
                WAVEFORMATEX* raw_mix = nullptr;
                if (SUCCEEDED(client->GetMixFormat(&raw_mix)) && raw_mix) {
                    mix_fmt.reset(raw_mix);
                    use_fmt = raw_mix;
                }
            }

            if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                          200000, 0, use_fmt, nullptr))) {
                teardown_client();
                return false;
            }
            if (FAILED(client->GetService(__uuidof(IAudioCaptureClient),
                                          reinterpret_cast<void**>(capture.GetAddressOf()))) ||
                !capture) {
                teardown_client();
                return false;
            }
            kind = inspect_format(use_fmt);
            channels = std::max<int>(1, use_fmt->nChannels);
            sample_rate = std::max<int>(8000, static_cast<int>(use_fmt->nSamplesPerSec));
            if (FAILED(client->Start())) {
                teardown_client();
                return false;
            }
            if (saw_active_client) {
                reconfigs.fetch_add(1, std::memory_order_relaxed);
            }
            saw_active_client = true;
            has_last_nonsilent = false;
            return true;
        };

        auto last_default_check = std::chrono::steady_clock::now();
        std::wstring watched_default = default_render_id(enumerator.Get());

        for (;;) {
            bool stop_now = false;
            bool want_stream = false;
            bool want_mute = false;
            bool need_reconfig = false;
            {
                std::unique_lock lock(mutex);
                if (!streaming_flag && !stopping) {
                    teardown_client();
                    mute_scope.restore();
                    reconfigure = true;
                    cv.wait(lock, [&] { return stopping || streaming_flag; });
                }
                stop_now = stopping;
                want_stream = streaming_flag;
                want_mute = host_muted_flag;
                need_reconfig = reconfigure;
                reconfigure = false;
            }
            if (stop_now) break;
            if (!want_stream) continue;

            const auto now = std::chrono::steady_clock::now();
            const bool watch_default = !want_mute || !mute_scope.using_virtual_sink();
            if (!need_reconfig && watch_default &&
                now - last_default_check >= std::chrono::milliseconds(1500)) {
                last_default_check = now;
                const std::wstring cur = default_render_id(enumerator.Get());
                if (!cur.empty() && cur != watched_default) {
                    watched_default = cur;
                    need_reconfig = true;
                }
            }

            if (need_reconfig || !capture) {
                if (!open_client(want_mute)) {
                    std::unique_lock lock(mutex);
                    cv.wait_for(lock, std::chrono::milliseconds(500),
                                [&] { return stopping || reconfigure || !streaming_flag; });
                    continue;
                }
                if (!want_mute || !mute_scope.using_virtual_sink()) {
                    watched_default = default_render_id(enumerator.Get());
                }
            }

            UINT32 packet_frames = 0;
            HRESULT hr = capture->GetNextPacketSize(&packet_frames);
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED || hr == AUDCLNT_E_SERVICE_NOT_RUNNING) {
                teardown_client();
                continue;
            }
            if (FAILED(hr) || packet_frames == 0) {
                std::unique_lock lock(mutex);
                cv.wait_for(lock, std::chrono::milliseconds(4),
                            [&] { return stopping || reconfigure || !streaming_flag; });
                continue;
            }

            while (packet_frames > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED || hr == AUDCLNT_E_SERVICE_NOT_RUNNING) {
                    teardown_client();
                    break;
                }
                if (FAILED(hr) || frames == 0) {
                    if (SUCCEEDED(hr)) capture->ReleaseBuffer(0);
                    break;
                }
                if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) {
                    discontinuities.fetch_add(1, std::memory_order_relaxed);
                }
                if (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) {
                    timestamp_errors.fetch_add(1, std::memory_order_relaxed);
                }
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    silent_packets.fetch_add(1, std::memory_order_relaxed);
                    has_last_nonsilent = false;
                    chunk_has_silent = true;
                    const size_t silent = std::max<size_t>(
                        1, static_cast<size_t>(std::llround(
                               static_cast<double>(frames) * kTargetRate / sample_rate)));
                    fifo.insert(fifo.end(), silent, 0);
                } else if (data) {
                    if (kind == SampleKind::Pcm16) {
                        mix_int16_to_mono_48k(reinterpret_cast<const int16_t*>(data),
                                              frames, channels, sample_rate, fifo);
                    } else {
                        mix_to_mono_int16_48k(reinterpret_cast<const float*>(data),
                                              frames, channels, sample_rate, fifo);
                    }
                }
                capture->ReleaseBuffer(frames);

                while (fifo.size() - fifo_head >= kChunkSamples) {
                    MiniRtcAudioFrame frame{};
                    frame.data = reinterpret_cast<const char*>(fifo.data() + fifo_head);
                    frame.size = kChunkSamples * sizeof(int16_t);
                    frame.captured_timestamp = 0;
                    if (send) send(frame);
                    chunks.fetch_add(1, std::memory_order_relaxed);
                    if (!chunk_has_silent) {
                        const auto emit_now = std::chrono::steady_clock::now();
                        if (has_last_nonsilent) {
                            const auto ms = static_cast<uint64_t>(std::max<int64_t>(
                                0, std::chrono::duration_cast<std::chrono::milliseconds>(
                                       emit_now - last_nonsilent_time).count()));
                            record_gap(ms);
                        }
                        last_nonsilent_time = emit_now;
                        has_last_nonsilent = true;
                    }
                    fifo_head += kChunkSamples;
                }
                if (fifo_head == fifo.size()) {
                    fifo.clear();
                    fifo_head = 0;
                    chunk_has_silent = false;
                } else if (fifo_head >= kChunkSamples * 4) {
                    fifo.erase(fifo.begin(), fifo.begin() + static_cast<ptrdiff_t>(fifo_head));
                    fifo_head = 0;
                }

                if (FAILED(capture->GetNextPacketSize(&packet_frames))) {
                    packet_frames = 0;
                }
            }
        }

        teardown_client();
        mute_scope.restore();
        if (SUCCEEDED(com_hr)) CoUninitialize();
    }
};

AudioCapture::AudioCapture(Send send) : impl_(std::make_unique<Impl>(std::move(send))) {}
AudioCapture::~AudioCapture() = default;

void AudioCapture::set_streaming(bool enabled) {
    {
        std::lock_guard lock(impl_->mutex);
        if (impl_->streaming_flag == enabled) return;
        impl_->streaming_flag = enabled;
        impl_->reconfigure = true;
    }
    impl_->cv.notify_all();
}

void AudioCapture::set_host_muted(bool muted) {
    {
        std::lock_guard lock(impl_->mutex);
        if (impl_->host_muted_flag == muted) return;
        impl_->host_muted_flag = muted;
        impl_->reconfigure = true;
    }
    impl_->cv.notify_all();
}

bool AudioCapture::streaming() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->streaming_flag;
}

bool AudioCapture::host_muted() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->host_muted_flag;
}

void AudioCapture::stop() {
    if (impl_) impl_->stop();
}

AudioCapture::CaptureStats AudioCapture::take_stats() noexcept {
    CaptureStats s{};
    if (!impl_) return s;
    s.chunks = impl_->chunks.exchange(0, std::memory_order_relaxed);
    s.silent_packets = impl_->silent_packets.exchange(0, std::memory_order_relaxed);
    s.discontinuities = impl_->discontinuities.exchange(0, std::memory_order_relaxed);
    s.timestamp_errors = impl_->timestamp_errors.exchange(0, std::memory_order_relaxed);
    s.reconfigs = impl_->reconfigs.exchange(0, std::memory_order_relaxed);
    s.max_nonsilent_gap_ms = impl_->max_nonsilent_gap_ms.exchange(0, std::memory_order_relaxed);
    return s;
}

} // namespace sailframe::media
