#include "diagnostics.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <utility>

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

const char* direct_tier(MiniRtcTraversalMode route, DirectRouteTier tier) {
    if (route != MiniRtcTraversalP2P) return "na";
    if (tier == DirectRouteTier::Lan) return "lan";
    if (tier == DirectRouteTier::WanP2p) return "p2p";
    return "unknown";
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
    const auto calls = std::exchange(current_, Calls{});
    try {
        std::lock_guard lock(mutex_);
        completed_.zero += calls.zero;
        completed_.nonzero += calls.nonzero;
        completed_.us += calls.us;
        probe_.finish(video_);
        capture_.interval_ms += report.interval_ms;
        capture_.target_fps = report.target_fps;
        capture_.backend = report.backend;
        capture_.slots += report.slots;
        capture_.idle_slots += report.idle_slots;
        capture_.busy_slots += report.busy_slots;
        capture_.skipped_slots += report.skipped_slots;
        capture_.near_deadlines += report.near_deadlines;
        capture_.new_dxgi_frames += report.new_dxgi_frames;
        capture_.gpu_frames += report.gpu_frames;
        capture_.gpu_busy += report.gpu_busy;
        capture_.gpu_failures += report.gpu_failures;
        capture_.cpu_frames += report.cpu_frames;
        capture_.gpu_call_us += report.gpu_call_us;
        capture_.cpu_convert_us += report.cpu_convert_us;
        if (capture_.interval_ms > 0)
            capture_.dxgi_new_fps = 1000.0 * capture_.new_dxgi_frames / capture_.interval_ms;
        const auto samples = capture_.cadence_samples + report.cadence_samples;
        if (samples)
            capture_.dxgi_cadence_ms = (capture_.dxgi_cadence_ms * capture_.cadence_samples +
                report.dxgi_cadence_ms * report.cadence_samples) / samples;
        capture_.cadence_samples = samples;
        capture_.gpu_fallback_hr = report.gpu_fallback_hr;
        capture_.gpu_fallback_reason = report.gpu_fallback_reason;
    } catch (...) {}
}

void SessionDiagnostics::audio_capture(const media::AudioCapture::CaptureStats& stats) noexcept {
    try {
        std::lock_guard lock(mutex_);
        audio_.available = true;
        audio_.chunks += stats.chunks;
        audio_.silent_packets += stats.silent_packets;
        audio_.discontinuities += stats.discontinuities;
        audio_.timestamp_errors += stats.timestamp_errors;
        audio_.reconfigs += stats.reconfigs;
        audio_.max_nonsilent_gap_ms = std::max(audio_.max_nonsilent_gap_ms, stats.max_nonsilent_gap_ms);
    } catch (...) {}
}

void SessionDiagnostics::audio_send_result(int result) noexcept {
    if (result == 0) audio_send_ok_.fetch_add(1, std::memory_order_relaxed);
    else audio_send_err_.fetch_add(1, std::memory_order_relaxed);
}

void SessionDiagnostics::audio_network(std::uint32_t bitrate_bps, std::uint32_t rtp_packets) noexcept {
    try {
        std::lock_guard lock(mutex_);
        audio_bitrate_bps_ = bitrate_bps;
        if (rtp_packets) audio_rtp_packets_ = rtp_packets;
    } catch (...) {}
}

void SessionDiagnostics::send_result(int result, std::uint64_t call_us) noexcept {
    if (result == 0) ++current_.zero;
    else ++current_.nonzero;
    current_.us += call_us;
}

void SessionDiagnostics::network(MiniRtcTraversalMode route, std::uint32_t bitrate_bps,
                                 std::uint32_t rtp_packets, double rtt_ms,
                                 std::string_view encoder, DirectRouteTier tier) noexcept {
    try {
        std::lock_guard lock(mutex_);
        if (route != MiniRtcTraversalUnknown) {
            route_ = route;
            tier_ = tier;
        }
        bitrate_bps_ = bitrate_bps;
        // A selected-pair notification carries no counters. Don't reset an
        // established cumulative total on this transport to its default zero.
        if (rtp_packets) rtp_packets_ = rtp_packets;
        rtt_ms_ = std::isfinite(rtt_ms) && rtt_ms >= 0 ? rtt_ms : -1;
        auto sanitized = safe_encoder(encoder);
        if (sanitized != "unknown" || encoder_.empty()) encoder_ = std::move(sanitized);
    } catch (...) {}
}

std::string SessionDiagnostics::format_line(const Screen::CaptureReport& c,
        std::uint64_t api_zero, std::uint64_t api_nonzero, std::uint64_t api_call_us,
        std::uint32_t bitrate_bps,
        std::uint32_t rtp_packets, double rtt_ms, MiniRtcTraversalMode route,
        std::string_view encoder, DirectRouteTier tier, const VideoSample& video,
        const AudioSample& audio) {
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
        << " near_deadlines=" << c.near_deadlines
        << " capture_backend=" << (c.backend == Screen::Backend::wgc ? "wgc" :
            c.backend == Screen::Backend::dxgi ? "dxgi" : "unknown")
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
        << " video_probe=" << (video.available ? "v2" : "unavailable");
    if (video.available) {
        out << " video_observed=" << video.observed
            << " budget_fps=" << video.budget_fps
            << " admission_fps=" << video.admission_fps
            << " paused_drops=" << video.paused
            << " zero_budget_drops=" << video.no_budget
            << " transport_wait_drops=" << video.not_ready
            << " key_wait_drops=" << video.key_wait
            << " rate_control_drops=" << video.rate_control
            << " pacer_rejects=" << video.pacer
            << " pacer_full=" << video.queue_full
            << " pacer_expired=" << video.packet_expired
            << " pacer_max_ms=" << video.max_pacer_ms
            << " oldest_packet_max_ms=" << video.max_oldest_ms
            << " encode_queue_max_ms=" << video.max_encode_queue_ms
            << " encode_queue_drops=" << video.busy
            << " encode_admitted=" << video.admitted
            << " encode_calls=" << video.encode_calls
            << " encode_negative=" << video.encode_negative
            << " encoded_frames=" << video.encoded
            << " encoded_width=" << video.width << " encoded_height=" << video.height
            << " encoded_fps=" << (c.interval_ms > 0 ? 1000.0 * video.encoded / c.interval_ms : 0);
    }
    if (audio.available) {
        out << " audio_chunks=" << audio.chunks
            << " audio_silent_packets=" << audio.silent_packets
            << " audio_discontinuities=" << audio.discontinuities
            << " audio_timestamp_errors=" << audio.timestamp_errors
            << " audio_reconfigs=" << audio.reconfigs
            << " audio_max_nonsilent_gap_ms=" << audio.max_nonsilent_gap_ms
            << " audio_send_ok=" << audio.send_ok
            << " audio_send_err=" << audio.send_err
            << " audio_outbound_bitrate_bps=" << audio.outbound_bitrate_bps
            << " audio_outbound_rtp_packets_total=" << audio.outbound_rtp_packets;
    }
    out << " outbound_bitrate_bps=" << bitrate_bps
        << " outbound_rtp_packets_total=" << rtp_packets
        << " direct_tier=" << direct_tier(route, tier)
        << " encoder=" << safe_encoder(encoder)
        << " route=" << route_name(route)
        << " rtt_ms=" << (std::isfinite(rtt_ms) && rtt_ms >= 0 ? rtt_ms : -1.0)
        << "\r\n";
    return out.str();
}

bool SessionDiagnostics::append(std::string_view line) noexcept {
    if (file_.empty()) return false;
    try {
        constexpr ULONGLONG kMaxLogBytes = 2ULL * 1024 * 1024;
        const auto directory = file_.parent_path();
        if (!CreateDirectoryW(directory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            return false;
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (GetFileAttributesExW(file_.c_str(), GetFileExInfoStandard, &info)) {
            const ULONGLONG size =
                (static_cast<ULONGLONG>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
            if (size >= kMaxLogBytes) {
                std::filesystem::path rotated = file_;
                rotated += L".old";
                MoveFileExW(file_.c_str(), rotated.c_str(), MOVEFILE_REPLACE_EXISTING);
            }
        }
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
    Calls calls{};
    VideoSample video{};
    AudioSample audio{};
    std::uint32_t bitrate = 0, packets = 0;
    double rtt = -1;
    MiniRtcTraversalMode route = MiniRtcTraversalUnknown;
    DirectRouteTier tier = DirectRouteTier::Generic;
    std::string encoder;
    try {
        std::lock_guard lock(mutex_);
        if (capture_.interval_ms <= 0) return false;
        bitrate = bitrate_bps_; packets = rtp_packets_;
        rtt = rtt_ms_; route = route_; tier = tier_; encoder = encoder_;
        capture = std::exchange(capture_, Screen::CaptureReport{});
        calls = std::exchange(completed_, Calls{});
        video = std::exchange(video_, VideoSample{});
        audio = std::exchange(audio_, AudioSample{});
        const auto ok_s = audio_send_ok_.exchange(0, std::memory_order_relaxed);
        const auto err_s = audio_send_err_.exchange(0, std::memory_order_relaxed);
        if (audio.available || ok_s || err_s) {
            audio.available = true;
            audio.send_ok = ok_s;
            audio.send_err = err_s;
            audio.outbound_bitrate_bps = audio_bitrate_bps_;
            audio.outbound_rtp_packets = audio_rtp_packets_;
        }
    } catch (...) { return false; }
    try {
        // Drop a failed interval, but let the next complete interval retry.
        return append(format_line(capture, calls.zero, calls.nonzero, calls.us, bitrate,
                                  packets, rtt, route, encoder, tier, video, audio));
    } catch (...) { return false; }
}

} // namespace sailframe
