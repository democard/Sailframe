#include "host/diagnostics.h"

#include <windows.h>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace sailframe;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        ("SailframeDiagnosticsTest-" + std::to_string(GetCurrentProcessId()));
    try {
        std::filesystem::create_directories(root);
        const auto log_path = root / L"performance.log";
        SessionDiagnostics log(log_path);
        Screen::CaptureReport sample{};
        sample.interval_ms = 1000;
        sample.target_fps = 60;
        sample.slots = 60; sample.idle_slots = 4; sample.busy_slots = 2;
        sample.skipped_slots = 1; sample.new_dxgi_frames = 58; sample.dxgi_new_fps = 58.0;
        sample.near_deadlines = 3;
        sample.gpu_frames = 56; sample.gpu_busy = 2; sample.cpu_frames = 2;
        sample.gpu_call_us = 1200; sample.cpu_convert_us = 9000;
        sample.backend = Screen::Backend::wgc;
        sample.cadence_samples = 57;
        sample.dxgi_cadence_ms = 16;
        require(!log.write_second() && !std::filesystem::exists(log_path),
                "idle polling wrote a sample");
        log.send_result(0, 120); log.send_result(-1, 40);
        log.network(MiniRtcTraversalP2P, 1800000, 624, 23.5, "H265 (NVENC)", DirectRouteTier::Lan);
        log.capture(sample);
        // The writer wakes after a call from the NEXT frame-pump interval.
        log.send_result(0, 77);
        require(log.write_second(), "valid local log write failed");
        const auto line = read_file(log_path);
        require(line.find("utc=20") != std::string::npos &&
                line.find("sample_interval_ms=1000") != std::string::npos &&
                line.find("capture_target_fps=60") != std::string::npos &&
                line.find("capture_slots_per_s=60") != std::string::npos &&
                line.find("mini_rtc_send_calls_per_s=2") != std::string::npos,
                "timestamp or interval-normalized rates missing");
        for (const char* field : {"capture_slots=60", "idle_slots=4", "busy_slots=2",
                                  "skipped_slots=1 near_deadlines=3 ",
                                  "capture_backend=wgc", "dxgi_new_fps=58", "gpu_frames=56",
                                  "cpu_fallback_frames=2",
                                  "mini_rtc_send_calls=2", "mini_rtc_send_call_us=160",
                                  "mini_rtc_send_api_zero=1", "mini_rtc_send_api_nonzero=1",
                                  "outbound_bitrate_bps=1800000", "outbound_rtp_packets_total=624",
                                  "encoder=H265 (NVENC)", "route=direct", "direct_tier=lan", "rtt_ms=23.5"})
            require(line.find(field) != std::string::npos, "missing or mislabeled diagnostic field");

        require(!log.write_second(), "partial interval was consumed");
        require(line.find("video_probe=unavailable ") != std::string::npos &&
                line.find("encoded_fps=") == std::string::npos,
                "old SDK was reported as zero encoder output");
        std::shared_ptr<EncoderCounters> encoder;
        {
            const auto scope = log.paced_video();
            auto* probe = PacedVideoScopeV2::active();
            require(probe != nullptr, "missing paced probe");
            probe->current.available = true;
            probe->current.observed = 5;
            probe->current.paused = 1;
            probe->current.no_budget = 1;
            probe->current.not_ready = 1;
            probe->current.observe_pacer(85, 102, true, true);
            probe->current.admitted = 1;
            probe->current.budget_fps = 60;
            probe->current.admission_fps = 144;
            encoder = probe->encoder;
            encoder->queued(9);
            encoder->queued(2);
            ++encoder->calls;
        }
        require(!PacedVideoScopeV2::active(), "probe leaked outside paced send");
        log.capture(sample);
        encoder->output(2560, 1440);
        encoder->queued(7);
        auto slow = sample;
        slow.new_dxgi_frames = 20;
        slow.cadence_samples = 19;
        slow.dxgi_cadence_ms = 48;
        log.capture(slow);
        encoder->output(1280, 720); // Next interval even though writer has not run.
        log.network(MiniRtcTraversalP2P, 0, 0, -1, "", DirectRouteTier::WanP2p);
        require(log.write_second(), "delayed second write failed");
        const auto merged = read_file(log_path).substr(line.size());
        for (const char* field : {"sample_interval_ms=2000 ", "dxgi_new_fps=39 ",
                                  "skipped_slots=2 near_deadlines=6 ",
                                  "dxgi_cadence_ms=24 ", "mini_rtc_send_calls=1 ",
                                  "mini_rtc_send_call_us=77 ", "mini_rtc_send_calls_per_s=0.5 ",
                                  "video_probe=v2 ", "video_observed=5 ", "encode_admitted=1 ",
                                  "paused_drops=1 zero_budget_drops=1 transport_wait_drops=1 ",
                                  "pacer_rejects=1 pacer_full=1 pacer_expired=1 ",
                                  "pacer_max_ms=85 oldest_packet_max_ms=102 encode_queue_max_ms=9 ",
                                  "budget_fps=60 ", "admission_fps=144 ", "encode_calls=1 ",
                                  "encoded_frames=1 ", "encoded_fps=0.5 ",
                                  "encoded_width=2560 encoded_height=1440 ",
                                  "outbound_rtp_packets_total=624 ", "direct_tier=p2p ", "rtt_ms=-1\r\n"})
            require(merged.find(field) != std::string::npos, "mixed or stale sampling windows");
        log.capture(sample);
        require(log.write_second(), "late output missing");
        const auto late = read_file(log_path).substr(line.size() + merged.size());
        require(late.find("encoded_width=1280 encoded_height=720 ") != std::string::npos &&
                late.find("pacer_rejects=0 pacer_full=0 pacer_expired=0 ") != std::string::npos &&
                late.find("pacer_max_ms=-1 oldest_packet_max_ms=-1 encode_queue_max_ms=-1 ") != std::string::npos &&
                late.find("encoded_fps=1 ") != std::string::npos &&
                late.find("video_observed=0 ") != std::string::npos, "late output charged twice");

        const auto relay = SessionDiagnostics::format_line(sample, 0, 0, 0, 0, 0, -1,
            MiniRtcTraversalRelay, "", DirectRouteTier::Lan);
        require(relay.find("direct_tier=na ") != std::string::npos,
                "relay report retained a direct route label");

        const std::string secret = "C-123456789:secret-frame-message";
        const auto sanitized = SessionDiagnostics::format_line(sample, 0, 0, 0, 0, 0, -1,
            MiniRtcTraversalUnknown, secret);
        require(sanitized.find(secret) == std::string::npos &&
                sanitized.find("encoder=unknown") != std::string::npos,
                "untrusted text entered the diagnostic log");

        const auto blocker = root / L"not-a-directory";
        { std::ofstream file(blocker, std::ios::binary); file << "x"; }
        SessionDiagnostics unwritable(blocker / L"performance.log");
        unwritable.capture(sample);
        require(!unwritable.write_second(), "unwritable log path reported success");
        std::filesystem::remove(blocker);
        sample.backend = Screen::Backend::dxgi;
        unwritable.capture(sample);
        require(unwritable.write_second() &&
                read_file(blocker / L"performance.log").find("capture_backend=dxgi ") != std::string::npos,
                "transient failure disabled future diagnostics");
        // Verify audio diagnostics fields and per-interval reset.
        const auto audio_log_path = root / L"audio_perf.log";
        SessionDiagnostics audio_log(audio_log_path);
        media::AudioCapture::CaptureStats ac{};
        ac.chunks = 100; ac.silent_packets = 12; ac.discontinuities = 2;
        ac.timestamp_errors = 1; ac.reconfigs = 3; ac.max_nonsilent_gap_ms = 27;
        audio_log.audio_capture(ac);
        audio_log.audio_send_result(0);
        audio_log.audio_send_result(-1);
        audio_log.audio_network(64000, 500);
        audio_log.capture(sample);
        require(audio_log.write_second(), "audio diagnostic write failed");
        const auto audio_line = read_file(audio_log_path);
        for (const char* field : {"audio_chunks=100 ", "audio_silent_packets=12 ",
                                  "audio_discontinuities=2 ", "audio_timestamp_errors=1 ",
                                  "audio_reconfigs=3 ", "audio_max_nonsilent_gap_ms=27 ",
                                  "audio_send_ok=1 ", "audio_send_err=1 ",
                                  "audio_outbound_bitrate_bps=64000 ",
                                  "audio_outbound_rtp_packets_total=500 "})
            require(audio_line.find(field) != std::string::npos, "missing audio diagnostic field");
        // Next interval without audio events must omit audio_* fields.
        audio_log.capture(sample);
        require(audio_log.write_second(), "post-audio diagnostic write failed");
        const auto after_audio = read_file(audio_log_path).substr(audio_line.size());
        require(after_audio.find("audio_chunks=") == std::string::npos &&
                after_audio.find("audio_send_ok=") == std::string::npos,
                "audio diagnostic counters did not reset between intervals");

        std::filesystem::remove_all(root);
        std::cout << "PASS: diagnostic counters, schema, privacy filtering and write failure.\n";
        return 0;
    } catch (const std::exception& e) {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
        std::cerr << e.what() << '\n';
        return 1;
    }
}
