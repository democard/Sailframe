#include "diagnostics.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace sailframe {
namespace {
std::filesystem::path default_log_path() {
    wchar_t local[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (!length || length >= MAX_PATH) return {};
    return std::filesystem::path(local) / L"Sailframe" / L"performance.log";
}

std::string safe_encoder(std::string_view value) {
    if (value.empty()) return "unknown";
    if (value.size() > 100) return "unknown";
    for (unsigned char c : value) {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == ' ' || c == '_' || c == '-' ||
            c == '.' || c == '+' || c == '(' || c == ')';
        if (!allowed) return "unknown";
    }
    return std::string(value);
}

const char* route_name(MiniRtcTraversalMode route) {
    switch (route) {
    case MiniRtcTraversalP2P: return "direct";
    case MiniRtcTraversalRelay: return "relay";
    default: return "unknown";
    }
}

const char* fallback_name(const char* reason) {
    if (!reason) return "unknown";
    if (!std::strcmp(reason, "none")) return "none";
    if (!std::strcmp(reason, "rotation_or_odd_size")) return "rotation_or_odd_size";
    if (!std::strcmp(reason, "gpu_init_failure")) return "gpu_init_failure";
    if (!std::strcmp(reason, "gpu_convert_failure")) return "gpu_convert_failure";
    return "unknown";
}
} // namespace

SessionDiagnostics::SessionDiagnostics(std::filesystem::path file)
    : file_(file.empty() ? default_log_path() : std::move(file)) {}

void SessionDiagnostics::capture(const Screen::CaptureReport& report) noexcept {
    try {
        std::lock_guard lock(mutex_);
        capture_.interval_ms += report.interval_ms;
        capture_.target_fps = report.target_fps;
        capture_.slots += report.slots;
        capture_.idle_slots += report.idle_slots;
        capture_.busy_slots += report.busy_slots;
        capture_.skipped_slots += report.skipped_slots;
        capture_.new_dxgi_frames += report.new_dxgi_frames;
        capture_.gpu_frames += report.gpu_frames;
        capture_.gpu_busy += report.gpu_busy;
        capture_.gpu_failures += report.gpu_failures;
        capture_.cpu_frames += report.cpu_frames;
        capture_.gpu_call_us += report.gpu_call_us;
        capture_.cpu_convert_us += report.cpu_convert_us;
        capture_.dxgi_new_fps = report.dxgi_new_fps;
        capture_.dxgi_cadence_ms = report.dxgi_cadence_ms;
        capture_.gpu_fallback_hr = report.gpu_fallback_hr;
        capture_.gpu_fallback_reason = report.gpu_fallback_reason;
    } catch (...) {}
}

void SessionDiagnostics::send_result(int result, std::uint64_t call_us) noexcept {
    try {
        std::lock_guard lock(mutex_);
        if (result == 0) ++api_zero_;
        else ++api_nonzero_;
        api_call_us_ += call_us;
    } catch (...) {}
}

void SessionDiagnostics::network(MiniRtcTraversalMode route, std::uint32_t bitrate_bps,
                                 std::uint32_t rtp_packets, double rtt_ms,
                                 std::string_view encoder) noexcept {
    try {
        std::lock_guard lock(mutex_);
        const bool same_route = (route_ == route || route == MiniRtcTraversalUnknown);
        if (route != MiniRtcTraversalUnknown) route_ = route;
        bitrate_bps_ = bitrate_bps;
        rtp_packets_ = rtp_packets;
        if (std::isfinite(rtt_ms) && rtt_ms >= 0) rtt_ms_ = rtt_ms;
        else if (!same_route) rtt_ms_ = -1;
        auto sanitized = safe_encoder(encoder);
        if (sanitized != "unknown" || encoder_.empty()) encoder_ = std::move(sanitized);
    } catch (...) {}
}

std::string SessionDiagnostics::format_line(const Screen::CaptureReport& c,
        std::uint64_t api_zero, std::uint64_t api_nonzero, std::uint64_t api_call_us,
        std::uint32_t bitrate_bps,
        std::uint32_t rtp_packets, double rtt_ms, MiniRtcTraversalMode route,
        std::string_view encoder) {
    std::ostringstream out;
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    out << "SailframeDiag v=1 utc="
        << std::setfill('0') << std::setw(4) << utc.wYear << '-'
        << std::setw(2) << utc.wMonth << '-' << std::setw(2) << utc.wDay << 'T'
        << std::setw(2) << utc.wHour << ':' << std::setw(2) << utc.wMinute << ':'
        << std::setw(2) << utc.wSecond << '.' << std::setw(3) << utc.wMilliseconds << 'Z'
        << std::setfill(' ')
        << " sample_interval_ms=" << c.interval_ms
        << " capture_target_fps=" << c.target_fps
        << " capture_slots=" << c.slots
        << " capture_slots_per_s=" << (c.interval_ms > 0 ? 1000.0 * c.slots / c.interval_ms : 0)
        << " idle_slots=" << c.idle_slots
        << " busy_slots=" << c.busy_slots
        << " skipped_slots=" << c.skipped_slots
        << " dxgi_new_fps=" << c.dxgi_new_fps
        << " dxgi_cadence_ms=" << c.dxgi_cadence_ms
        << " gpu_frames=" << c.gpu_frames
        << " gpu_busy=" << c.gpu_busy
        << " gpu_failures=" << c.gpu_failures
        << " gpu_failure_hr=" << c.gpu_fallback_hr
        << " conversion_backend=" << (c.gpu_frames && c.cpu_frames ? "mixed_gpu_cpu" :
            c.cpu_frames ? "cpu_fallback" : c.gpu_frames ? "d3d11_nv12" : "unknown")
        << " gpu_fallback_reason=" << fallback_name(c.gpu_fallback_reason)
        << " gpu_blt_call_us=" << c.gpu_call_us
        << " cpu_fallback_frames=" << c.cpu_frames
        << " cpu_convert_us=" << c.cpu_convert_us
        << " mini_rtc_send_calls=" << (api_zero + api_nonzero)
        << " mini_rtc_send_calls_per_s=" << (c.interval_ms > 0 ?
            1000.0 * (api_zero + api_nonzero) / c.interval_ms : 0)
        << " mini_rtc_send_call_us=" << api_call_us
        << " mini_rtc_send_api_zero=" << api_zero
        << " mini_rtc_send_api_nonzero=" << api_nonzero
        << " outbound_bitrate_bps=" << bitrate_bps
        << " outbound_rtp_packets_total=" << rtp_packets
        << " encoder=" << safe_encoder(encoder)
        << " route=" << route_name(route)
        << " rtt_ms=" << (std::isfinite(rtt_ms) && rtt_ms >= 0 ? rtt_ms : -1.0)
        << "\r\n";
    return out.str();
}

bool SessionDiagnostics::append(std::string_view line) noexcept {
    if (file_.empty()) return false;
    try {
        const auto directory = file_.parent_path();
        if (!CreateDirectoryW(directory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            return false;
        HANDLE file = CreateFileW(file_.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        const bool ok = line.size() <= MAXDWORD &&
            WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) &&
            written == line.size();
        CloseHandle(file);
        return ok;
    } catch (...) { return false; }
}

bool SessionDiagnostics::write_second() noexcept {
    Screen::CaptureReport capture{};
    std::uint64_t api_zero = 0, api_nonzero = 0;
    std::uint64_t api_call_us = 0;
    std::uint32_t bitrate = 0, packets = 0;
    double rtt = -1;
    MiniRtcTraversalMode route = MiniRtcTraversalUnknown;
    std::string encoder;
    {
        std::lock_guard lock(mutex_);
        if (disabled_ || capture_.interval_ms <= 0) return false;
        capture = capture_;
        api_zero = api_zero_; api_nonzero = api_nonzero_; api_call_us = api_call_us_;
        bitrate = bitrate_bps_; packets = rtp_packets_;
        rtt = rtt_ms_; route = route_; encoder = encoder_;
        capture_ = {};
        api_zero_ = api_nonzero_ = api_call_us_ = 0;
    }
    try {
        if (append(format_line(capture, api_zero, api_nonzero, api_call_us, bitrate, packets,
                               rtt, route, encoder))) return true;
    } catch (...) {}
    std::lock_guard lock(mutex_);
    disabled_ = true;
    return false;
}

} // namespace sailframe
