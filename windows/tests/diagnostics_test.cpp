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
        sample.gpu_frames = 56; sample.gpu_busy = 2; sample.cpu_frames = 2;
        sample.gpu_call_us = 1200; sample.cpu_convert_us = 9000;
        log.capture(sample);
        log.send_result(0, 120); log.send_result(-1, 40);
        log.network(MiniRtcTraversalP2P, 1800000, 624, 23.5, "H265 (NVENC)");
        require(log.write_second(), "valid local log write failed");
        const auto line = read_file(log_path);
        require(line.find("utc=20") != std::string::npos &&
                line.find("sample_interval_ms=1000") != std::string::npos &&
                line.find("capture_target_fps=60") != std::string::npos &&
                line.find("capture_slots_per_s=60") != std::string::npos &&
                line.find("mini_rtc_send_calls_per_s=2") != std::string::npos,
                "timestamp or interval-normalized rates missing");
        for (const char* field : {"capture_slots=60", "idle_slots=4", "busy_slots=2",
                                  "dxgi_new_fps=58", "gpu_frames=56", "cpu_fallback_frames=2",
                                  "mini_rtc_send_calls=2", "mini_rtc_send_call_us=160",
                                  "mini_rtc_send_api_zero=1", "mini_rtc_send_api_nonzero=1",
                                  "outbound_bitrate_bps=1800000", "outbound_rtp_packets_total=624",
                                  "encoder=H265 (NVENC)", "route=direct", "rtt_ms=23.5"})
            require(line.find(field) != std::string::npos, "missing or mislabeled diagnostic field");

        const std::string secret = "C-123456789:secret-frame-message";
        const auto sanitized = SessionDiagnostics::format_line(sample, 0, 0, 0, 0, 0, -1,
            MiniRtcTraversalUnknown, secret);
        require(sanitized.find(secret) == std::string::npos &&
                sanitized.find("encoder=unknown") != std::string::npos,
                "untrusted text entered the diagnostic log");

        const auto blocker = root / L"not-a-directory";
        { std::ofstream file(blocker, std::ios::binary); file << "x"; }
        SessionDiagnostics unwritable(blocker / L"performance.log");
        require(!unwritable.write_second(), "unwritable log path reported success");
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
