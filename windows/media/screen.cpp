#include "screen.h"
#include "frame_pump.h"
#include "nv12.h"
#include "latest_frame.h"

#include <dxgi1_2.h>
#include <chrono>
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
    struct Sample { bool changed{}; Tick present{}; media::Nv12::Update converted = media::Nv12::Update::busy; };
    RECT bounds{};
    ComPtr<ID3D11Device> device;
    ComPtr<IDXGIOutput1> primary;
    ComPtr<IDXGIOutputDuplication> duplication;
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

                check(output.As(&primary), "Primary display");
                check(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                        D3D11_SDK_VERSION, &device, nullptr, nullptr),
                      "Desktop device");
                check(primary->DuplicateOutput(device.Get(), &duplication), "DuplicateOutput");
                duplication->GetDesc(&mode);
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
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> resource;
        // FramePump already paces capture. Never block a scheduled send while
        // waiting for a desktop present; the next slot will sample it.
        HRESULT hr = duplication->AcquireNextFrame(0, &info, &resource);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return {};
        check(hr, "AcquireNextFrame");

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
        return {changed, info.LastPresentTime.QuadPart, converted};
    }
};
} // namespace

struct Screen::Impl {
    FramePump pump;
    RECT bounds{};
    std::thread worker;

    explicit Impl(int fps) : pump(fps) {}

    void run(Monitor& display, const Submit& submit, const Report& report) {
        PhysicalCoordinates physical;
        media::Nv12 frames(*display.device.Get(), bounds.right - bounds.left,
                           bounds.bottom - bounds.top, display.mode.Rotation);
        auto hz = clock_frequency();
        Tick started = clock_now(), next_check = started + hz;
        media::LatestFrame latest;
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
            // Leave changes pending in DXGI while all textures are retained.
            bool ready = frames.available();
            if (!ready) {
                if (slot.started - started > 5 * hz)
                    throw std::runtime_error("Desktop capture stalled");
                return Result::busy;
            }
            Monitor::Sample sample = display.sample(frames);
            media::Nv12::Update updated =
                sample.changed ? sample.converted : media::Nv12::Update::busy;
            if (sample.changed) {
                // Count a fresh DXGI-presented desktop frame independently of
                // the requested capture rate and MiniRTC admission.
                ++new_dxgi_frames;
                if (last_present && sample.present > last_present) {
                    cadence_sum_ms += 1000.0 * static_cast<double>(sample.present - last_present) /
                                      static_cast<double>(hz);
                    ++cadence_samples;
                }
                last_present = sample.present;
            }
            if (sample.changed && updated == media::Nv12::Update::busy)
                return Result::busy;
            // A desktop update replaces the cached image; unchanged slots still
            // submit that immutable image at the requested rate. This keeps
            // video wallpapers and sudden motion from restarting at a low rate.
            if (latest.observe(sample.changed)) {
                submit(frames.frame());
                return Result::submitted;
            }
            if (slot.started - started > 5 * hz)
                throw std::runtime_error("Desktop capture stalled");
            return Result::idle;
        }, [&](const Counts& counts, Tick elapsed) {
            if (!report) return;
            const double seconds = static_cast<double>(elapsed) / static_cast<double>(hz);
            if (seconds <= 0) return;
            const auto n = frames.stats();
            CaptureReport current{};
            current.interval_ms = seconds * 1000.0;
            current.target_fps = target_fps;
            current.slots = delta(counts.submitted + counts.idle + counts.busy,
                                  previous_counts.submitted + previous_counts.idle + previous_counts.busy);
            current.idle_slots = delta(counts.idle, previous_counts.idle);
            current.busy_slots = delta(counts.busy, previous_counts.busy);
            current.skipped_slots = delta(counts.skipped, previous_counts.skipped);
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
    Monitor display;
    impl_->bounds = display.bounds;
    impl_->worker = std::thread([impl = impl_.get(), display = std::move(display),
                                 send = std::move(submit), failed = std::move(failed),
                                 observe = std::move(report)]() mutable {
        try {
            impl->run(display, send, observe);
        } catch (...) {
            failed();
        }
    });
}

Screen::~Screen() { stop(); }

RECT Screen::bounds() const { return impl_->bounds; }

void Screen::set_fps(int fps) { impl_->pump.set_fps(fps); }

void Screen::stop() {
    impl_->pump.stop();
    if (impl_->worker.joinable()) impl_->worker.join();
}
} // namespace sailframe
