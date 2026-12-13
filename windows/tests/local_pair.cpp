// Manual test: two MiniRTC peers in one process. No signalling server, desktop
// capture, credentials or input injection. Both ICE endpoints must be local.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include "host/streams.h"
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
constexpr auto frame_period = std::chrono::microseconds(1'000'000 / 60);
constexpr auto phase_duration = 3s;
constexpr std::array channels{control_stream, "keyboard", "mouse", "cursor_image"};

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
    std::atomic<unsigned> dark{0}, light{0};
    std::atomic<int64_t> motion_started_us{0}, first_motion_us{0};

    ~Endpoint() {
        if (peer) {
            MiniRtcCloseDirectSession(peer);
            MiniRtcDestroyPeer(&peer);
        }
    }

    void start(bool host, const std::string& address) {
        remote = host ? "viewer" : "host";
        endpoint = address + ":";
        MiniRtcParams params{};
        params.user_id = host ? "host" : "viewer";
        params.user_data = this;
        params.enable_srtp = true;
        params.turn_mode = MiniRtcTurnDisabled;
        params.hardware_acceleration = true;
        params.video_frame_rate = 60;
        params.video_quality = MiniRtcVideoQualityHigh;
        params.video_content_type = MiniRtcVideoContentType::ScreenContent;
        params.video_degradation_preference = MiniRtcVideoDegradationPreference::MaintainFrameRate;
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
                if (y < 80) ++self.dark;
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

void exercise() {
    require(!MiniRtcConfigureLogging(MiniRtcLogOff, nullptr, nullptr), "logging");
    const auto address = local_address();
    Endpoint host, viewer;
    viewer.start(false, address);
    host.start(true, address);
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
    MiniRtcVideoFrame frame{reinterpret_cast<const char*>(pixels.data()), pixels.size(), width, height};
    unsigned sent = 0;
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
                // Fixed 60 Hz deadlines prevent loop/pump speed from defining the
                // source cadence. Do not burst to compensate for a missed slot.
                std::fill_n(pixels.begin(), width * height,
                            moving ? ((alternating++ & 1u) ? 210 : 190) : 40);
                frame.captured_timestamp = MiniRtcGetSystemTimeMicros(host.peer);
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
    const auto encoded_static = viewer.encoded_frames.load() - encoded_before_static;
    const auto decoded_static = viewer.decoded_frames.load() - decoded_before_static;
    const auto dark_static = viewer.dark.load() - dark_before;

    const auto encoded_before_motion = viewer.encoded_frames.load();
    const auto decoded_before_motion = viewer.decoded_frames.load();
    const auto light_before = viewer.light.load();
    const auto [motion_sent, motion_ms] = run_phase(true);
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
    const auto expected_min = [](int64_t elapsed_ms) {
        return static_cast<unsigned>((elapsed_ms * 60 * 90) / 100'000);
    };
    std::cout << "static: " << static_ms << " ms, submitted=" << static_sent
              << ", encoded=" << encoded_static << ", decoded=" << decoded_static
              << ", dark=" << dark_static << ", min=" << expected_min(static_ms) << "\n"
              << "motion: " << motion_ms << " ms, submitted=" << motion_sent
              << ", encoded=" << encoded_motion << ", decoded=" << decoded_motion
              << ", light=" << light_motion << ", min=" << expected_min(motion_ms)
              << ", first-motion=" << recovery_ms << " ms\n"
              << "total decoded=" << decoded_total << ", total encoded=" << encoded_total
              << ", submitted=" << sent << "\n" << std::flush;
    require(static_sent >= expected_min(static_ms), "static source cadence below 60 fps");
    require(encoded_static >= expected_min(static_ms), "static encoded cadence below 60 fps");
    require(decoded_static >= expected_min(static_ms), "static decoded cadence below 60 fps");
    require(dark_static >= expected_min(static_ms), "static decoded pixels not sustained");
    require(motion_sent >= expected_min(motion_ms), "motion source cadence below 60 fps");
    require(encoded_motion >= expected_min(motion_ms), "motion encoded cadence below 60 fps");
    require(decoded_motion >= expected_min(motion_ms), "motion decoded cadence below 60 fps");
    require(light_motion >= expected_min(motion_ms), "motion decoded pixels not sustained");
    require(recovery_ms <= 500, "motion not visible within 500 ms");
    constexpr auto all = (1u << channels.size()) - 1;
    require(host.received == all && viewer.received == all, "bidirectional reliable streams");
}
} // namespace

int main() {
    try {
        exercise();
        std::cout << "PASS: same-host P2P/SRTP, four reliable streams both ways, "
                     "640x360 H.265 at 60 FPS target, teardown\n";
    } catch (const std::runtime_error& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
