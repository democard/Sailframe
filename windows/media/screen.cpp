#include "screen.h"
#include "frame_pump.h"
#include "host/network_guard.h"
#include "nv12.h"
#include "latest_frame.h"
#include "wgc_capture.h"

#include <dxgi1_2.h>
#include <atomic>
#include <chrono>
#include <future>
#include <stdexcept>
#include <thread>

namespace sailframe {
using media::check;
using Microsoft::WRL::ComPtr;

namespace {
struct PhysicalCoordinates {
    DPI_AWARENESS_CONTEXT previous = SetThreadDpiAwarenessContext(
        DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ~PhysicalCoordinates() { if (previous) SetThreadDpiAwarenessContext(previous); }
};

struct Monitor {
    struct Sample {
        bool changed{};
        Tick present{};
        media::Nv12::Update converted = media::Nv12::Update::busy;
        bool mouse_state_valid{};
        bool cursor_embedded{};
    };
    RECT bounds{};
    HMONITOR hmonitor{};
    ComPtr<ID3D11Device> device;
    ComPtr<IDXGIOutput1> primary;
    ComPtr<IDXGIOutputDuplication> duplication;
    std::unique_ptr<media::WgcCapture> wgc;
    DXGI_OUTDUPL_DESC mode{};

    Monitor() {
        PhysicalCoordinates physical;
        ComPtr<IDXGIFactory1> factory;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "DXGI factory");
        for (UINT a = 0;; ++a) {
            ComPtr<IDXGIAdapter1> adapter;
            auto hr = factory->EnumAdapters1(a, &adapter);
            if (hr == DXGI_ERROR_NOT_FOUND) break;
            check(hr, "Display adapter");
            for (UINT i = 0;; ++i) {
                ComPtr<IDXGIOutput> output;
                hr = adapter->EnumOutputs(i, &output);
                if (hr == DXGI_ERROR_NOT_FOUND) break;
                check(hr, "Display output");
                DXGI_OUTPUT_DESC desc{};
                check(output->GetDesc(&desc), "Display description");
                // Only the primary monitor starts at the desktop origin.
                bounds = desc.DesktopCoordinates;
                if (!desc.AttachedToDesktop || bounds.left || bounds.top) continue;

                hmonitor = desc.Monitor;
                mode.Rotation = desc.Rotation;
                check(output.As(&primary), "Primary display");
                check(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                        D3D11_SDK_VERSION, &device, nullptr, nullptr),
                      "Desktop device");
                const UINT width = static_cast<UINT>(bounds.right - bounds.left);
                const UINT height = static_cast<UINT>(bounds.bottom - bounds.top);
                wgc = media::WgcCapture::create(device.Get(), hmonitor, width, height);
                if (wgc) {
                    // WGC is already in the monitor's displayed orientation.
                    mode.Rotation = DXGI_MODE_ROTATION_IDENTITY;
                } else {
                    check(primary->DuplicateOutput(device.Get(), &duplication), "DuplicateOutput");
                    duplication->GetDesc(&mode);
                }
                return;
            }
        }
        throw std::runtime_error("Primary display unavailable");
    }

    void check_output() const {
        DXGI_OUTPUT_DESC current{};
        check(primary->GetDesc(&current), "Check display");
        if (!current.AttachedToDesktop || !EqualRect(&current.DesktopCoordinates, &bounds))
            throw std::runtime_error("Primary display changed");
        check(device->GetDeviceRemovedReason(), "Capture device lost");
    }

    Sample sample(media::Nv12& frames) {
        if (wgc) {
            Sample result{};
            result.mouse_state_valid = true;
            result.changed = wgc->update_latest(frames, result.converted, result.present);
            return result;
        }
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> resource;
        // FramePump already paces capture. Never block a scheduled send while
        // waiting for a desktop present; the next slot will sample it.
        HRESULT hr = duplication->AcquireNextFrame(0, &info, &resource);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return {};
        check(hr, "AcquireNextFrame");

        const bool mouse_valid = info.LastMouseUpdateTime.QuadPart != 0;
        const bool embedded = mouse_valid && info.PointerPosition.Visible == FALSE;
        // A pointer update alone does not establish a valid initial image.
        // Finish all reads of the DXGI surface before returning to the host.
        bool changed = info.LastPresentTime.QuadPart != 0;
        media::Nv12::Update converted = media::Nv12::Update::busy;
        try {
            if (changed) {
                ComPtr<ID3D11Texture2D> texture;
                check(resource.As(&texture), "Desktop texture");
                converted = frames.update(*texture.Get());
            }
        } catch (...) {
            duplication->ReleaseFrame();
            throw;
        }
        check(duplication->ReleaseFrame(), "ReleaseFrame");
        return {changed, info.LastPresentTime.QuadPart, converted, mouse_valid, embedded};
    }
};
} // namespace

struct Screen::Impl {
    FramePump pump;
    RECT bounds{};
    std::atomic_bool cursor_embedded{false};
    std::thread worker;

    explicit Impl(int fps) : pump(fps) {}

    void run(Monitor& display, const Submit& submit, const Report& report) {
        MmcssThreadGuard mmcss(L"Games");
        PhysicalCoordinates physical;
        media::Nv12 frames(*display.device.Get(), bounds.right - bounds.left,
                           bounds.bottom - bounds.top, display.mode.Rotation);
        auto hz = clock_frequency();
        const double present_hz = display.wgc ? 10'000'000.0 : static_cast<double>(hz);
        Tick next_check = clock_now() + hz;
        media::LatestFrame latest;
        media::CaptureStall stall(5 * hz);
        Tick last_present = 0;
        int target_fps = 0;
        std::uint64_t new_dxgi_frames = 0;
        double cadence_sum_ms = 0;
        std::uint64_t cadence_samples = 0;
        Counts previous_counts{};
        std::uint64_t previous_new_dxgi_frames = 0;
        media::Nv12::Stats previous_nv12{};
        auto delta = [](std::uint64_t current, std::uint64_t prior) {
            return current >= prior ? current - prior : current;
        };
        pump.run([&](Slot slot) {
            target_fps = slot.fps;
            if (slot.started >= next_check) {
                display.check_output();
                next_check = slot.started + hz;
            }
            const auto blocked = [&](Result result) {
                if (stall.blocked(slot.started))
                    throw std::runtime_error("Desktop capture stalled");
                return result;
            };
            // Leave changes pending while all textures are retained.
            if (!frames.available()) return blocked(Result::busy);
            Monitor::Sample sample = display.sample(frames);
            if (sample.mouse_state_valid) {
                cursor_embedded.store(sample.cursor_embedded, std::memory_order_relaxed);
            }
            bool updated = sample.changed;
            if (sample.changed) {
                // Capture-source updates, not unique pixels or encoded frames.
                ++new_dxgi_frames;
                if (last_present && sample.present > last_present) {
                    cadence_sum_ms += 1000.0 * static_cast<double>(sample.present - last_present) /
                                      present_hz;
                    ++cadence_samples;
                }
                last_present = sample.present;
            } else if (const auto retry = frames.retry_pending()) {
                // A retry is a conversion, not another desktop present.
                if (*retry == media::Nv12::Update::busy) return blocked(Result::busy);
                updated = true;
            }
            if (sample.changed && sample.converted == media::Nv12::Update::busy)
                return blocked(Result::busy);
            // A desktop update replaces the cached image; unchanged slots still
            // submit that immutable image at the requested rate. This keeps
            // video wallpapers and sudden motion from restarting at a low rate.
            if (latest.observe(updated)) {
                submit(frames.frame());
                stall.submitted();
                return Result::submitted;
            }
            return blocked(Result::idle);
        }, [&](const Counts& counts, Tick elapsed) {
            if (!report) return;
            const double seconds = static_cast<double>(elapsed) / static_cast<double>(hz);
            if (seconds <= 0) return;
            const auto n = frames.stats();
            CaptureReport current{};
            current.backend = display.wgc ? Backend::wgc : Backend::dxgi;
            current.cadence_samples = cadence_samples;
            current.interval_ms = seconds * 1000.0;
            current.target_fps = target_fps;
            current.slots = delta(counts.submitted + counts.idle + counts.busy,
                                  previous_counts.submitted + previous_counts.idle + previous_counts.busy);
            current.idle_slots = delta(counts.idle, previous_counts.idle);
            current.busy_slots = delta(counts.busy, previous_counts.busy);
            current.skipped_slots = delta(counts.skipped, previous_counts.skipped);
            current.near_deadlines = delta(counts.near_deadlines, previous_counts.near_deadlines);
            current.new_dxgi_frames = delta(new_dxgi_frames, previous_new_dxgi_frames);
            current.dxgi_new_fps = static_cast<double>(current.new_dxgi_frames) / seconds;
            if (cadence_samples) current.dxgi_cadence_ms = cadence_sum_ms / cadence_samples;
            current.gpu_frames = delta(n.gpu_frames, previous_nv12.gpu_frames);
            current.gpu_busy = delta(n.gpu_busy, previous_nv12.gpu_busy);
            current.gpu_failures = delta(n.gpu_failures, previous_nv12.gpu_failures);
            current.cpu_frames = delta(n.cpu_frames, previous_nv12.cpu_frames);
            current.gpu_call_us = delta(n.gpu_call_us, previous_nv12.gpu_call_us);
            current.cpu_convert_us = delta(n.cpu_convert_us, previous_nv12.cpu_convert_us);
            current.gpu_fallback_hr = n.fallback_hr;
            current.gpu_fallback_reason = n.fallback_reason;
            try { report(current); } catch (...) { /* diagnostics never stop capture */ }
            previous_counts = counts;
            previous_new_dxgi_frames = new_dxgi_frames;
            previous_nv12 = n;
            cadence_sum_ms = 0;
            cadence_samples = 0;
        });
    }
};

Screen::Screen(int fps, Submit submit, Failed failed, Report report) {
    if (!submit || !failed) throw std::invalid_argument("Missing screen callback");
    impl_ = std::make_unique<Impl>(fps);
    // Keep WinRT initialization and teardown on the capture thread. The caller
    // still needs synchronous startup errors and bounds before enabling input.
    std::promise<void> initialized;
    auto ready = initialized.get_future();
    impl_->worker = std::thread([impl = impl_.get(), initialized = std::move(initialized),
                                 send = std::move(submit), failed = std::move(failed),
                                 observe = std::move(report)]() mutable {
        bool started = false;
        try {
            Monitor display;
            impl->bounds = display.bounds;
            initialized.set_value();
            started = true;
            impl->run(display, send, observe);
        } catch (...) {
            if (started) failed();
            else initialized.set_exception(std::current_exception());
        }
    });
    try {
        ready.get();
    } catch (...) {
        impl_->worker.join();
        throw;
    }
}

Screen::~Screen() { stop(); }

RECT Screen::bounds() const { return impl_->bounds; }

bool Screen::cursor_embedded() const {
    return impl_->cursor_embedded.load(std::memory_order_relaxed);
}

bool Screen::set_fps(int fps) { return impl_->pump.set_fps(fps); }

void Screen::stop() {
    impl_->pump.stop();
    if (impl_->worker.joinable()) impl_->worker.join();
}
} // namespace sailframe
