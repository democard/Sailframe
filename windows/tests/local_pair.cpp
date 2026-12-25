// Manual test: two MiniRTC peers in one process. No signalling server, desktop
// capture, credentials or input injection. Both ICE endpoints must be local.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include "host/streams.h"
#include "sdk/video_probe.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace {
using Clock = std::chrono::steady_clock;
using namespace sailframe;
constexpr char session[] = "local-pair";
constexpr int width = 640, height = 360;
constexpr auto phase_duration = 3s;
constexpr std::array channels{control_stream, "keyboard", "mouse", "cursor_image"};

// Three pairs of gray tiles: shadows, midtones, highlights. Each step is 16 Y.
constexpr std::array gray_levels{32, 48, 112, 128, 200, 216};
constexpr int gray_left = 160, tile = 16;

void draw_static_detail(unsigned char* luma) {
    for (int y = 32; y < 48; ++y) {
        auto* row = luma + y * width;
        for (int x = 32; x < 96; x += 4) row[x] = 220;
        auto* patch = row + gray_left;
        for (int level : gray_levels) patch = std::fill_n(patch, tile, level);
    }
    // Inverse polarity, horizontal strokes on a light background.
    for (int y = 32; y < 96; ++y)
        std::fill_n(luma + y * width + 128, 16, y % 4 == 0 ? 40 : 220);
}

bool preserves_gray_steps(const unsigned char* luma) {
    const auto* p = luma + 40 * width + gray_left + tile / 2;
    int previous = 0;
    for (size_t i = 0; i < gray_levels.size(); ++i, p += tile) {
        const int value = (p[0] + p[1] + p[width] + p[width + 1] + 2) / 4;
        const int error = value - gray_levels[i];
        if (error < -12 || error > 12 || (i % 2 == 1 && value - previous < 8)) return false;
        previous = value;
    }
    return true;
}

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

// MiniRTC rejects loopback. Pick an assigned private IPv4 address, never an
// argument or hostname. Direct mode binds ICE to this address and disables TURN.
std::string local_address() {
    ULONG size = 0;
    require(GetAdaptersAddresses(AF_INET, 0, nullptr, nullptr, &size) == ERROR_BUFFER_OVERFLOW,
            "cannot enumerate adapters");
    std::vector<unsigned char> buffer(size);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
    require(GetAdaptersAddresses(AF_INET, 0, nullptr, adapters, &size) == NO_ERROR,
            "cannot read adapters");
    for (auto* a = adapters; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp) continue;
        MIB_IF_ROW2 link{};
        link.InterfaceLuid = a->Luid;
        if (GetIfEntry2(&link) != NO_ERROR || !link.InterfaceAndOperStatusFlags.HardwareInterface) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->DadState != IpDadStatePreferred) continue;
            auto ip = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr;
            const auto x = ip.S_un.S_un_b;
            if (x.s_b1 == 10 || (x.s_b1 == 172 && x.s_b2 >= 16 && x.s_b2 < 32) ||
                (x.s_b1 == 192 && x.s_b2 == 168)) {
                char text[INET_ADDRSTRLEN]{};
                if (InetNtopA(AF_INET, &ip, text, sizeof text)) return text;
            }
        }
    }
    throw std::runtime_error("no private IPv4 address on a local adapter");
}

void viewer_streams(MiniRtcPeerPtr* peer) {
    // Mirror the Android controller table in engine/bridge.cpp.
    for (auto audio : {"control_audio", "microphone"})
        require(!MiniRtcAddAudioStream(peer, audio), "audio stream");
    require(!MiniRtcAddDataStream(peer, "data", false), "data stream");
    for (auto name : {"mouse", "keyboard", "control_data", "cursor_image",
                      "clipboard", "file", "file_feedback"})
        require(!MiniRtcAddDataStream(peer, name, true), "reliable stream");
}

struct Endpoint {
    MiniRtcPeerPtr* peer = nullptr;
    std::string_view remote;
    std::string endpoint;
    std::mutex mutex;
    std::vector<std::string> signals;
    std::atomic<bool> connected{false}, secure{false}, failed{false};
    std::atomic<unsigned> received{0};
    std::atomic<unsigned> encoded_frames{0}, decoded_frames{0};
    std::atomic<bool> reported_video_outbound{false};
    std::atomic<unsigned> dark{0}, light{0};
    bool check_detail = false;
    std::atomic<unsigned> sharp{0}, dark_lines{0}, gray_steps{0};
    std::atomic<int64_t> motion_started_us{0}, first_motion_us{0};

    ~Endpoint() {
        if (peer) {
            MiniRtcCloseDirectSession(peer);
            MiniRtcDestroyPeer(&peer);
        }
    }

    void start(bool host, const std::string& address, int fps) {
        check_detail = fps == 144;
        remote = host ? "viewer" : "host";
        endpoint = address + ":";
        MiniRtcParams params{};
        params.user_id = host ? "host" : "viewer";
        params.user_data = this;
        params.enable_srtp = true;
        params.turn_mode = MiniRtcTurnDisabled;
        params.hardware_acceleration = true;
        params.video_frame_rate = fps;
        params.video_quality = MiniRtcVideoQualityHigh;
        params.video_content_type = MiniRtcVideoContentType::ScreenContent;
        params.video_degradation_preference = fps == 144
            ? MiniRtcVideoDegradationPreference::Balanced
            : MiniRtcVideoDegradationPreference::MaintainFrameRate;
        params.on_connection_status = [](MiniRtcConnectionStatus status, const char*, size_t, void* ctx) {
            auto& self = *static_cast<Endpoint*>(ctx);
            if (status == MiniRtcConnectionConnected) self.connected = true;
            if (status >= MiniRtcConnectionDisconnected) self.failed = true;
        };
        params.on_net_status_report = [](const char*, size_t, MiniRtcTraversalMode path,
                const MiniRtcNetTrafficStats* stats, const char* from, size_t len, void* ctx) {
            auto& self = *static_cast<Endpoint*>(ctx);
            if (path == MiniRtcTraversalUnknown) return;
            if (!stats || path != MiniRtcTraversalP2P || std::string_view(from, len) != self.remote ||
                std::string_view(stats->local_endpoint).find(self.endpoint) != 0 ||
                std::string_view(stats->remote_endpoint).find(self.endpoint) != 0) {
                self.failed = true;
                return;
            }
            self.secure = stats->srtp_active;
            const auto& video = stats->video_outbound_stats;
            if (video.bitrate > 0 && video.rtp_packet_count > 0)
                self.reported_video_outbound = true;
        };
        params.on_receive_data_buffer = [](const char* data, size_t size, const char* from, size_t len,
                                          const char* stream, size_t n, void* ctx) {
            auto& self = *static_cast<Endpoint*>(ctx);
            auto label = std::string_view(stream, n);
            if (std::string_view(from, len) != self.remote || std::string_view(data, size) != label) return;
            for (unsigned i = 0; i < channels.size(); ++i)
                if (label == channels[i]) self.received |= 1u << i;
        };
        if (!host) {
            params.on_receive_encoded_video = [](const uint8_t* data, size_t size,
                    int64_t, const char* from, size_t len, const char* stream,
                    size_t n, void* ctx) {
                auto& self = *static_cast<Endpoint*>(ctx);
                if (!data || !size || std::string_view(from, len) != self.remote ||
                    std::string_view(stream, n) != display_stream) {
                    self.failed = true;
                    return 0;
                }
                ++self.encoded_frames;
                return 0;
            };
            params.on_receive_video_frame = [](const MiniRtcVideoFrame* f,
                    const char* from, size_t len, const char* stream, size_t n, void* ctx) {
                auto& self = *static_cast<Endpoint*>(ctx);
                if (std::string_view(from, len) != self.remote ||
                    std::string_view(stream, n) != display_stream || !f || !f->data ||
                    f->width != width || f->height != height || f->size < width * height * 3 / 2) {
                    self.failed = true;
                    return;
                }
                ++self.decoded_frames;
                const auto y = static_cast<unsigned char>(f->data[width * height / 2 + width / 2]);
                if (y < 80) {
                    ++self.dark;
                    if (self.check_detail) {
                        const auto* luma = reinterpret_cast<const unsigned char*>(f->data);
                        const auto* row = luma + 40 * width + 32;
                        const auto* column = luma + 32 * width + 136;
                        int bright_contrast = 0, dark_contrast = 0;
                        for (int i = 0; i < 64; i += 4) {
                            bright_contrast += row[i] - row[i + 2];
                            dark_contrast += column[(i + 2) * width] - column[i * width];
                        }
                        if (bright_contrast >= 16 * 100) ++self.sharp;
                        if (dark_contrast >= 16 * 100) ++self.dark_lines;
                        if (preserves_gray_steps(luma)) ++self.gray_steps;
                    }
                }
                if (y > 175) {
                    ++self.light;
                    if (self.motion_started_us.load()) {
                        int64_t unset = 0;
                        self.first_motion_us.compare_exchange_strong(
                            unset, std::chrono::duration_cast<std::chrono::microseconds>(
                                       Clock::now().time_since_epoch()).count());
                    }
                }
            };
        }
        // Match the production PC → tablet stream. The tablet build explicitly
        // advertises its hardware HEVC decoder and the host negotiates H.265.
        peer = MiniRtcCreatePeerWithVideoCodec(&params, nullptr, MiniRtcVideoCodec::H265);
        require(peer, "create peer");
        if (host) require(register_streams(peer), "host streams");
        else viewer_streams(peer);

        MiniRtcDirectOptions options{};
        options.struct_size = sizeof(options);
        options.version = 1;
        options.local_id = params.user_id;
        options.remote_id = remote.data();
        options.session_id = session;
        options.local_address = options.remote_address = address.c_str();
        options.offerer = host;
        options.context = this;
        options.send_signal = [](const char* data, size_t size, void* ctx) {
            auto& self = *static_cast<Endpoint*>(ctx);
            try {
                std::lock_guard guard(self.mutex);
                self.signals.emplace_back(data, size);
                return 0;
            } catch (...) { return -1; }
        };
        options.on_error = [](MiniRtcDirectError, void* ctx) { static_cast<Endpoint*>(ctx)->failed = true; };
        require(!MiniRtcInitDirectPeer(peer, &options), "direct init");
        require(!MiniRtcStartDirectSession(peer, host), "direct start");
    }

    void deliver(Endpoint& other) {
        std::vector<std::string> pending;
        {
            std::lock_guard guard(mutex);
            pending.swap(signals);
        }
        // The send callback returns signalling-server envelopes; the direct API
        // accepts only the session-bound subset without routing identities.
        for (const auto& raw : pending) {
            const auto in = nlohmann::json::parse(raw);
            nlohmann::json message{{"session_id", session}};
            if (in.at("type") == "new_candidate") {
                message["type"] = "candidate";
                message["ufrag"] = in.at("ufrag");
                if (in.at("sdp") == "a=end-of-candidates\r\n") message["end_of_candidates"] = true;
                else message["candidate"] = in.at("sdp");
            } else {
                message["type"] = in.at("type");
                message["sdp"] = in.at("sdp");
            }
            const auto s = message.dump();
            require(!MiniRtcReceiveDirectSignal(other.peer, s.data(), s.size()), "direct signal");
        }
    }

    void probe() {
        for (std::string_view name : channels)
            require(!MiniRtcSendReliableDataFrameToPeer(peer, name.data(), name.size(), name.data(),
                                                        remote.data(), remote.size()), "data send");
    }
};

void exercise(int fps) {
    require(!MiniRtcConfigureLogging(MiniRtcLogOff, nullptr, nullptr), "logging");
    const auto address = local_address();
    Endpoint host, viewer;
    viewer.start(false, address, fps);
    host.start(true, address, fps);
    auto pump = [&] {
        host.deliver(viewer);
        viewer.deliver(host);
        require(!host.failed && !viewer.failed, "local transport");
    };
    auto deadline = Clock::now() + 12s;
    while (!host.secure || !viewer.secure || !host.connected || !viewer.connected) {
        pump();
        require(Clock::now() < deadline, "waiting for SRTP");
        std::this_thread::sleep_for(5ms);
    }
    host.probe();
    viewer.probe();

    std::vector<unsigned char> pixels(width * height * 3 / 2, 128);
    std::fill_n(pixels.begin(), width * height, 40);
    if (fps == 144) draw_static_detail(pixels.data());
    MiniRtcVideoFrame frame{reinterpret_cast<const char*>(pixels.data()), pixels.size(), width, height};
    unsigned sent = 0;
    const auto frame_period = std::chrono::microseconds(1'000'000 / fps);
    VideoProbe probe;
    auto run_phase = [&](bool moving) {
        const auto before = Clock::now();
        const auto end = before + phase_duration;
        auto next = before;
        unsigned phase_sent = 0;
        unsigned alternating = 0;
        if (moving) {
            viewer.first_motion_us = 0;
            viewer.motion_started_us = std::chrono::duration_cast<std::chrono::microseconds>(
                before.time_since_epoch()).count();
        }
        while (Clock::now() < end) {
            pump();
            require(host.secure && viewer.secure, "SRTP lost");
            const auto now = Clock::now();
            if (now >= next) {
                // Fixed deadlines prevent loop/pump speed from defining the
                // source cadence. Do not burst to compensate for a missed slot.
                if (moving)
                    std::fill_n(pixels.begin(), width * height, (alternating++ & 1u) ? 210 : 190);
                frame.captured_timestamp = MiniRtcGetSystemTimeMicros(host.peer);
                const PacedVideoScopeV2 paced(probe);
                require(!MiniRtcSendVideoFrameToPeer(host.peer, &frame, display_stream,
                                                     host.remote.data(), host.remote.size()),
                        "video send");
                ++phase_sent;
                ++sent;
                next += frame_period;
                if (next <= now) next = now + frame_period;
            } else {
                std::this_thread::sleep_until(std::min(next, now + 1ms));
            }
        }
        return std::pair{phase_sent, std::chrono::duration_cast<std::chrono::milliseconds>(
                                         Clock::now() - before).count()};
    };
    const auto encoded_before_static = viewer.encoded_frames.load();
    const auto decoded_before_static = viewer.decoded_frames.load();
    const auto dark_before = viewer.dark.load();
    const auto [static_sent, static_ms] = run_phase(false);
    VideoSample still{};
    probe.finish(still);
    const auto encoded_static = viewer.encoded_frames.load() - encoded_before_static;
    const auto decoded_static = viewer.decoded_frames.load() - decoded_before_static;
    const auto dark_static = viewer.dark.load() - dark_before;
    const auto sharp_static = viewer.sharp.load();
    const auto dark_lines_static = viewer.dark_lines.load();
    const auto gray_steps_static = viewer.gray_steps.load();

    const auto encoded_before_motion = viewer.encoded_frames.load();
    const auto decoded_before_motion = viewer.decoded_frames.load();
    const auto light_before = viewer.light.load();
    const auto [motion_sent, motion_ms] = run_phase(true);
    VideoSample motion{};
    probe.finish(motion);
    const auto encoded_motion = viewer.encoded_frames.load() - encoded_before_motion;
    const auto decoded_motion = viewer.decoded_frames.load() - decoded_before_motion;
    const auto light_motion = viewer.light.load() - light_before;
    // Let the final encoded frames reach the decoder before taking final counts.
    const auto drain_deadline = Clock::now() + 500ms;
    while (Clock::now() < drain_deadline) {
        pump();
        std::this_thread::sleep_for(1ms);
    }
    const auto encoded_total = viewer.encoded_frames.load();
    const auto decoded_total = viewer.decoded_frames.load();
    const auto first_motion = viewer.first_motion_us.load();
    const auto recovery_ms = first_motion && viewer.motion_started_us
        ? (first_motion - viewer.motion_started_us.load()) / 1000 : INT64_MAX;
    const auto expected_min = [fps](int64_t elapsed_ms) {
        return static_cast<unsigned>((elapsed_ms * fps * 90) / 100'000);
    };
    std::cout << "static: " << static_ms << " ms, submitted=" << static_sent
              << ", target=" << fps << ", budget=" << still.budget_fps
              << ", admitted=" << still.admitted << ", encoder outputs=" << still.encoded
              << ", sharp=" << sharp_static;
    if (fps == 144)
        std::cout << ", dark-lines=" << dark_lines_static << ", gray-steps=" << gray_steps_static;
    std::cout << ", encoded=" << encoded_static << ", decoded=" << decoded_static
              << ", dark=" << dark_static << ", min=" << expected_min(static_ms) << "\n"
              << "motion: " << motion_ms << " ms, submitted=" << motion_sent
              << ", encoded=" << encoded_motion << ", decoded=" << decoded_motion
              << ", light=" << light_motion << ", min=" << expected_min(motion_ms)
              << ", first-motion=" << recovery_ms << " ms\n"
              << "total decoded=" << decoded_total << ", total encoded=" << encoded_total
              << ", submitted=" << sent << "\n" << std::flush;
    if (fps == 144) {
        const auto check_admission = [](const VideoSample& s, unsigned submitted) {
            require(s.available && s.observed == submitted, "paced SDK hook missing");
            require(s.observed == s.paused + s.no_budget + s.not_ready + s.key_wait +
                    s.rate_control + s.pacer + s.busy + s.admitted, "admission count mismatch");
            require(s.pacer >= std::max(s.queue_full, s.packet_expired) &&
                    s.pacer <= s.queue_full + s.packet_expired, "pacer causes double-counted");
            require(s.max_encode_queue_ms >= 0, "encoder queue not observed");
        };
        check_admission(still, static_sent);
        check_admission(motion, motion_sent);
        require(still.admission_fps == fps, "SDK lowered paced input rate");
        require(still.width == width && still.height == height, "unexpected static encode size");
        require(sharp_static >= expected_min(static_ms), "static fine-line contrast below threshold");
        require(dark_lines_static >= expected_min(static_ms), "static dark-line contrast below threshold");
        require(gray_steps_static >= expected_min(static_ms), "static gray steps lost or distorted");
        require(still.encoded >= expected_min(static_ms), "static encoder output below threshold");
    }
    require(static_sent >= expected_min(static_ms), "static source cadence below threshold");
    require(encoded_static >= expected_min(static_ms), "static encoded cadence below threshold");
    require(decoded_static >= expected_min(static_ms), "static decoded cadence below threshold");
    require(dark_static >= expected_min(static_ms), "static decoded pixels not sustained");
    require(motion_sent >= expected_min(motion_ms), "motion source cadence below threshold");
    require(encoded_motion >= expected_min(motion_ms), "motion encoded cadence below threshold");
    require(decoded_motion >= expected_min(motion_ms), "motion decoded cadence below threshold");
    require(light_motion >= expected_min(motion_ms), "motion decoded pixels not sustained");
    require(recovery_ms <= 500, "motion not visible within 500 ms");
    require(host.reported_video_outbound, "missing video bitrate or cumulative RTP count");
    constexpr auto all = (1u << channels.size()) - 1;
    require(host.received == all && viewer.received == all, "bidirectional reliable streams");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc > 2 || (argc == 2 && std::string_view(argv[1]) != "--144"))
            throw std::runtime_error("usage: local_pair [--144]");
        const int fps = argc == 2 ? 144 : 60;
        exercise(fps);
        std::cout << "PASS: same-host P2P/SRTP, four reliable streams both ways, "
                     "640x360 H.265 at " << fps << " FPS target, teardown\n";
    } catch (const std::runtime_error& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
