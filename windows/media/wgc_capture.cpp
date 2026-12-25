#include "wgc_capture.h"

#include <cwchar>
#include <dxgi.h>
#include <roapi.h>
#include <stdexcept>
#include <windows.foundation.h>
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winstring.h>

namespace sailframe::media {
namespace {
using Microsoft::WRL::ComPtr;
namespace WGC = ABI::Windows::Graphics::Capture;
namespace WGD3D = ABI::Windows::Graphics::DirectX::Direct3D11;
constexpr int pool_size = 2;

struct RuntimeDlls {
    HMODULE combase = nullptr;
    HMODULE d3d11 = nullptr;

    using RoInitFn = HRESULT(WINAPI*)(RO_INIT_TYPE);
    using RoUninitFn = void(WINAPI*)();
    using RoGetFactoryFn = HRESULT(WINAPI*)(HSTRING, REFIID, void**);
    using WinStrRefFn = HRESULT(WINAPI*)(PCWSTR, UINT32, HSTRING_HEADER*, HSTRING*);
    using CreateD3DFn = HRESULT(WINAPI*)(IDXGIDevice*, IInspectable**);

    RoInitFn ro_init = nullptr;
    RoUninitFn ro_uninit = nullptr;
    RoGetFactoryFn ro_get_factory = nullptr;
    WinStrRefFn win_str_ref = nullptr;
    CreateD3DFn create_d3d_device = nullptr;
    bool loaded = false;

    RuntimeDlls() {
        combase = LoadLibraryW(L"combase.dll");
        d3d11 = LoadLibraryW(L"d3d11.dll");
        if (!combase || !d3d11) return;
        ro_init = reinterpret_cast<RoInitFn>(GetProcAddress(combase, "RoInitialize"));
        ro_uninit = reinterpret_cast<RoUninitFn>(GetProcAddress(combase, "RoUninitialize"));
        ro_get_factory = reinterpret_cast<RoGetFactoryFn>(
            GetProcAddress(combase, "RoGetActivationFactory"));
        win_str_ref = reinterpret_cast<WinStrRefFn>(
            GetProcAddress(combase, "WindowsCreateStringReference"));
        create_d3d_device = reinterpret_cast<CreateD3DFn>(
            GetProcAddress(d3d11, "CreateDirect3D11DeviceFromDXGIDevice"));
        loaded = ro_init && ro_uninit && ro_get_factory && win_str_ref && create_d3d_device;
    }

    ~RuntimeDlls() {
        if (d3d11) FreeLibrary(d3d11);
        if (combase) FreeLibrary(combase);
    }
};

template<typename T>
void close_winrt(ComPtr<T>& obj) {
    if (!obj) return;
    ComPtr<ABI::Windows::Foundation::IClosable> closable;
    if (SUCCEEDED(obj.As(&closable)) && closable) closable->Close();
    obj.Reset();
}
} // namespace

struct WgcCapture::Impl {
    RuntimeDlls dlls;
    bool ro_initialized = false;
    UINT width = 0;
    UINT height = 0;
    ComPtr<WGD3D::IDirect3DDevice> winrt_device;
    ComPtr<WGC::IGraphicsCaptureItem> item;
    ComPtr<WGC::IDirect3D11CaptureFramePool> pool;
    ComPtr<WGC::IGraphicsCaptureSession> session;

    ~Impl() {
        close_winrt(session);
        close_winrt(pool);
        item.Reset();
        winrt_device.Reset();
        if (ro_initialized && dlls.ro_uninit) {
            dlls.ro_uninit();
            ro_initialized = false;
        }
    }
};

WgcCapture::WgcCapture(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
WgcCapture::~WgcCapture() = default;

std::unique_ptr<WgcCapture> WgcCapture::create(ID3D11Device* device, HMONITOR monitor,
                                               UINT expected_width, UINT expected_height) {
    if (!device || !monitor || !expected_width || !expected_height) return nullptr;

    auto impl = std::make_unique<Impl>();
    if (!impl->dlls.loaded) return nullptr;

    const HRESULT ro_hr = impl->dlls.ro_init(RO_INIT_MULTITHREADED);
    if (SUCCEEDED(ro_hr)) {
        impl->ro_initialized = true;
    } else if (ro_hr != RPC_E_CHANGED_MODE) {
        return nullptr;
    }

    ComPtr<IDXGIDevice> dxgi_device;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi_device))) || !dxgi_device) {
        return nullptr;
    }
    ComPtr<IInspectable> inspectable_dev;
    if (FAILED(impl->dlls.create_d3d_device(dxgi_device.Get(), &inspectable_dev)) ||
        !inspectable_dev || FAILED(inspectable_dev.As(&impl->winrt_device)) || !impl->winrt_device) {
        return nullptr;
    }

    auto make_hstring_ref = [&](const wchar_t* literal, HSTRING_HEADER& header, HSTRING& out) {
        const UINT32 len = static_cast<UINT32>(wcslen(literal));
        return SUCCEEDED(impl->dlls.win_str_ref(literal, len, &header, &out));
    };

    HSTRING_HEADER item_header{};
    HSTRING item_class{};
    ComPtr<IGraphicsCaptureItemInterop> item_interop;
    if (!make_hstring_ref(RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureItem,
                          item_header, item_class) ||
        FAILED(impl->dlls.ro_get_factory(item_class, IID_PPV_ARGS(&item_interop))) ||
        !item_interop) {
        return nullptr;
    }
    if (FAILED(item_interop->CreateForMonitor(
            monitor, __uuidof(WGC::IGraphicsCaptureItem),
            reinterpret_cast<void**>(impl->item.GetAddressOf()))) ||
        !impl->item) {
        return nullptr;
    }

    ABI::Windows::Graphics::SizeInt32 size{};
    if (FAILED(impl->item->get_Size(&size)) ||
        size.Width <= 0 || size.Height <= 0 ||
        static_cast<UINT>(size.Width) != expected_width ||
        static_cast<UINT>(size.Height) != expected_height) {
        return nullptr;
    }
    impl->width = expected_width;
    impl->height = expected_height;

    HSTRING_HEADER pool_header{};
    HSTRING pool_class{};
    ComPtr<WGC::IDirect3D11CaptureFramePoolStatics2> pool_statics;
    if (!make_hstring_ref(RuntimeClass_Windows_Graphics_Capture_Direct3D11CaptureFramePool,
                          pool_header, pool_class) ||
        FAILED(impl->dlls.ro_get_factory(pool_class, IID_PPV_ARGS(&pool_statics))) ||
        !pool_statics) {
        return nullptr;
    }
    if (FAILED(pool_statics->CreateFreeThreaded(
            impl->winrt_device.Get(),
            ABI::Windows::Graphics::DirectX::DirectXPixelFormat_B8G8R8A8UIntNormalized,
            pool_size, size, &impl->pool)) ||
        !impl->pool) {
        return nullptr;
    }

    if (FAILED(impl->pool->CreateCaptureSession(impl->item.Get(), &impl->session)) || !impl->session) {
        return nullptr;
    }

    // Cursor exclusion is mandatory here; fall back to DXGI if unavailable.
    ComPtr<WGC::IGraphicsCaptureSession2> session2;
    if (FAILED(impl->session.As(&session2)) || !session2 ||
        FAILED(session2->put_IsCursorCaptureEnabled(FALSE))) {
        return nullptr;
    }

    // Suppress the yellow capture border on Windows 11 when supported.
    ComPtr<WGC::IGraphicsCaptureSession3> session3;
    if (SUCCEEDED(impl->session.As(&session3)) && session3) {
        session3->put_IsBorderRequired(FALSE);
    }

    if (FAILED(impl->session->StartCapture())) {
        return nullptr;
    }

    return std::unique_ptr<WgcCapture>(new WgcCapture(std::move(impl)));
}

bool WgcCapture::update_latest(Nv12& frames, Nv12::Update& converted,
                              std::int64_t& present_100ns) {
    ComPtr<WGC::IDirect3D11CaptureFrame> newest;
    for (int i = 0; i < pool_size; ++i) {
        ComPtr<WGC::IDirect3D11CaptureFrame> next;
        check(impl_->pool->TryGetNextFrame(&next), "WGC frame");
        if (!next) break;
        newest = std::move(next);
    }
    if (!newest) return false;

    ABI::Windows::Graphics::SizeInt32 content{};
    check(newest->get_ContentSize(&content), "WGC size");
    if (static_cast<UINT>(content.Width) != impl_->width ||
        static_cast<UINT>(content.Height) != impl_->height)
        throw std::runtime_error("WGC display size changed");

    ComPtr<WGD3D::IDirect3DSurface> surface;
    ComPtr<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess> access;
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(newest->get_Surface(&surface)) || !surface ||
        FAILED(surface.As(&access)) || !access ||
        FAILED(access->GetInterface(IID_PPV_ARGS(&texture))) || !texture) {
        throw std::runtime_error("WGC surface unavailable");
    }

    ABI::Windows::Foundation::TimeSpan timestamp{};
    present_100ns = SUCCEEDED(newest->get_SystemRelativeTime(&timestamp)) ? timestamp.Duration : 0;
    converted = frames.update(*texture.Get());
    return true;
}

} // namespace sailframe::media
