#include "route_classify.h"
#include "video.h"

#include <android/native_window_jni.h>
#include <jni.h>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>

namespace {
JavaVM* jvm = nullptr;
enum Event { Registration = 1, Signal, Connection, Network, Control, Cursor, Frame, Delivery };
constexpr char display[] = "Display1";
constexpr const char* streams[] = {"control_data", "keyboard", "mouse"};

struct CallbackEnv {
    JNIEnv* env = nullptr;
    bool attached = false;

    CallbackEnv() {
        if (jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED)
            attached = jvm->AttachCurrentThread(&env, nullptr) == JNI_OK;
    }
    ~CallbackEnv() {
        if (attached) jvm->DetachCurrentThread();
    }
};

std::string utf(JNIEnv* env, jstring value) {
    auto* data = env->GetStringUTFChars(value, nullptr);
    if (!data) return {};
    std::string result(data);
    env->ReleaseStringUTFChars(value, data);
    return result;
}

struct Session;
struct Peer {
    Session& session;
    const bool control;
    std::string login;
    MiniRtcParams params{};
    MiniRtcPeerPtr* rtc = nullptr;
};

struct Session {
    jobject owner;
    jmethodID callback;
    const std::string target;
    Peer id{*this, false, {}};
    Peer controller{*this, true, {}};
    bool joined = false;
    std::atomic<bool> closing{false}, secure{false}, streaming{false};
    std::atomic<int> decoded{0}, presented{0};

    // Written only by the presentation thread, or between detach and attach.
    int width = 0, height = 0, generation = 0;
    sailframe::Video video{[this](int w, int h) {
        ++presented;
        if (width == w && height == h) return;
        width = w;
        height = h;
        emit(Frame, w, h, generation);
    }};

    Session(JNIEnv* env, jobject link, jmethodID event, std::string remote)
        : owner(env->NewGlobalRef(link)), callback(event), target(std::move(remote)) {}

    ~Session() {
        closing = true;
        video.stop();
        if (joined) MiniRtcLeaveConnection(controller.rtc, target.c_str());
        if (controller.rtc) MiniRtcDestroyPeer(&controller.rtc);
        if (id.rtc) MiniRtcDestroyPeer(&id.rtc);
        CallbackEnv scope;
        if (scope.env && owner) scope.env->DeleteGlobalRef(owner);
    }

    bool matches(const char* id, size_t length) const {
        return id && std::string_view(id, length) == target;
    }

    void emit(Event kind, int a = 0, int b = 0, int c = 0,
              std::string_view payload = {}) const {
        if (closing || payload.size() > 256 * 1024) return;
        CallbackEnv scope;
        JNIEnv* env = scope.env;
        if (!env) return;
        jbyteArray bytes = nullptr;
        if (payload.data()) {
            auto n = static_cast<jsize>(payload.size());
            bytes = env->NewByteArray(n);
            if (bytes && n)
                env->SetByteArrayRegion(bytes, 0, n, reinterpret_cast<const jbyte*>(payload.data()));
        }
        if (!env->ExceptionCheck())
            env->CallVoidMethod(owner, callback, static_cast<jint>(kind), a, b, c, bytes);
        if (bytes) env->DeleteLocalRef(bytes);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
};

void signal(MiniRtcSignalStatus status, const char*, size_t, void* context) {
    auto& p = *static_cast<Peer*>(context);
    p.session.emit(Signal, status, p.control);
}

void delivery(const char* data, size_t size, void* context) {
    if (!data || !size || size > 32768) return;
    std::string_view message(data, size);
    if (message.find("join_delivery") != message.npos ||
        message.find("REMOTE_UNRESPONSIVE") != message.npos)
        static_cast<Peer*>(context)->session.emit(Delivery, 0, 0, 0, message);
}

void connection(MiniRtcConnectionStatus status, const char*, size_t, void* context) {
    auto& p = *static_cast<Peer*>(context);
    if (p.control) p.session.emit(Connection, status);
}

void network(const char* id, size_t length, MiniRtcTraversalMode mode,
             const MiniRtcNetTrafficStats* stats, const char* remote, size_t remoteLength,
             void* context) {
    auto& p = *static_cast<Peer*>(context);
    auto& s = p.session;
    if (!p.control) {
        // Login registration may include the server-assigned local secret.
        // It is routed only to the keystore, never to a log or the UI.
        if (mode == MiniRtcTraversalUnknown && id && length && length <= 4096)
            s.emit(Registration, 0, 0, 0, {id, length});
        return;
    }
    if (!stats || !s.matches(remote, remoteLength)) return;
    s.secure = stats->srtp_active;
    const double ms = stats->rtt_ms;
    int rtt = ms >= 0 && ms < 1e7 ? static_cast<int>(std::lround(ms)) : -1;
    // Carry transport counters alongside the decoder name so a 5 FPS report
    // can be separated into sender starvation, packet loss, and rendering.
    const auto& inbound = stats->video_inbound_stats;
    std::string detail = std::to_string(inbound.bitrate) + "\t" +
        std::to_string(inbound.rtp_packet_count) + "\t" +
        std::to_string(inbound.loss_rate) + "\t" +
        std::string(stats->video_decoder,
                    strnlen(stats->video_decoder, sizeof(stats->video_decoder)));
    const int emitted_mode =
        mode == MiniRtcTraversalP2P
            ? static_cast<int>(sailframe::classify_direct_route(stats->local_endpoint,
                                                                stats->remote_endpoint))
            : static_cast<int>(mode);
    s.emit(Network, emitted_mode, rtt, stats->srtp_active,
           detail);
}

void payload(const char* data, size_t size, const char* remote, size_t length,
             const char* stream, size_t count, void* context) {
    auto& s = static_cast<Peer*>(context)->session;
    if (!data || !size || !stream || !s.matches(remote, length)) return;
    const std::string_view channel(stream, count);
    if (channel == "control_data")
        s.emit(Control, 0, 0, 0, {data, size});
    else if ((channel == "mouse" || channel == "cursor_image") && s.secure &&
             size <= 64 * 1024 + 1024) {
        // A peer can send a bitmap just once, before our first frame arrives.
        // Older peers multiplex images on mouse. Coordinates only belong on mouse.
        s.emit(Cursor, channel == "cursor_image", 0, 0, {data, size});
    }
}

void picture(const MiniRtcVideoFrame* frame, const char* remote, size_t length,
             const char* stream, size_t count, void* context) {
    auto& s = static_cast<Peer*>(context)->session;
    if (!frame || !stream || !s.streaming || !s.secure || s.closing ||
        !s.matches(remote, length) || std::string_view(stream, count) != display) return;
    ++s.decoded;
    s.video.offer(*frame);
}

bool create(Peer& peer) {
    auto& params = peer.params;
    params.user_id = peer.login.c_str();
    params.user_data = &peer;
    params.on_signal_status = signal;
    params.on_connection_status = connection;
    params.on_net_status_report = network;
    if (peer.control) {
        params.native_video_output = true;
        params.on_signal_message = delivery;
        params.on_receive_data_buffer = payload;
        params.on_receive_video_frame = picture;
    }

    // HEVC is offered only if the tablet reports a hardware decoder. The
    // default H.264 negotiation remains available for older Windows hosts.
    peer.rtc = MiniRtcCreatePeerWithVideoCodec(&params, nullptr, MiniRtcVideoCodec::H265);
    if (!peer.rtc) return false;
    if (peer.control) {
        // Preserve the desktop stream table. Only the three outgoing streams in
        // 'streams' are writable; cursor images are receive-only.
        for (auto audio : {"control_audio", "microphone"})
            if (MiniRtcAddAudioStream(peer.rtc, audio)) return false;
        if (MiniRtcAddDataStream(peer.rtc, "data", false)) return false;
        for (auto channel : {"mouse", "keyboard", "control_data", "cursor_image",
                             "clipboard", "file", "file_feedback"})
            if (MiniRtcAddDataStream(peer.rtc, channel, true)) return false;
    }
    return MiniRtcInit(peer.rtc) == 0;
}

Session& from(jlong handle) {
    return *reinterpret_cast<Session*>(handle);
}
} // namespace

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
    if (MiniRtcSetAndroidJavaVm(vm) != 0 ||
        MiniRtcConfigureLogging(MiniRtcLogOff, nullptr, nullptr) != 0) return JNI_ERR;
    jvm = vm;
    return JNI_VERSION_1_6;
}

#define LINK(method) Java_dev_sailframe_remote_engine_Link_##method

extern "C" JNIEXPORT jlong JNICALL LINK(nOpen)(
    JNIEnv* env, jobject link, jstring host, jint port, jstring identity,
    jstring roots, jstring target, jint quality, jint fps, jint routeMode) {
    try {
        auto cls = env->GetObjectClass(link);
        auto event = env->GetMethodID(cls, "onNative", "(IIII[B)V");
        env->DeleteLocalRef(cls);
        if (!event) return 0;
        const auto bundle = utf(env, roots);
        const auto address = utf(env, host);
        MiniRtcSignalServerAddress parsed{};
        if (bundle.empty() || MiniRtcParseSignalServerAddress(address.data(), address.size(), &parsed) ||
            (parsed.port && parsed.port != port) || setenv("SSL_CERT_FILE", bundle.c_str(), 1))
            return 0;

        auto s = std::make_unique<Session>(env, link, event, utf(env, target));
        auto& params = s->id.params;
        if (!s->owner || address.size() >= sizeof(params.signal_server_ip)) return 0;
        std::memcpy(params.signal_server_ip, address.c_str(), address.size() + 1);
        params.signal_server_port = port;
        params.enable_srtp = true;
        params.turn_mode = routeMode == 2 ? MiniRtcTurnForceUdpTcp
                         : routeMode == 1 ? MiniRtcTurnDisabled
                                          : MiniRtcTurnAutoUdpTcp;
        params.hardware_acceleration = true;
        params.video_content_type = MiniRtcVideoContentType::ScreenContent;
        params.video_quality = static_cast<MiniRtcVideoQuality>(quality);
        params.video_frame_rate = fps;
        params.video_degradation_preference = MiniRtcVideoDegradationPreference::MaintainFrameRate;
        s->controller.params = params;
        s->id.login = utf(env, identity);
        if (!create(s->id)) return 0;
        return reinterpret_cast<jlong>(s.release());
    } catch (...) {
        return 0;
    }
}

extern "C" JNIEXPORT jboolean JNICALL LINK(nController)(
    JNIEnv* env, jclass, jlong handle, jstring localId) {
    auto& s = from(handle);
    try {
        if (s.controller.rtc) return false;
        constexpr char info[] = R"({"type":"client_info","version":"sailframe","platform":"android"})";
        MiniRtcSendSignalMessage(s.id.rtc, info, sizeof(info) - 1);
        s.controller.login = "C-" + utf(env, localId);
        return create(s.controller);
    } catch (...) {
        return false;
    }
}

extern "C" JNIEXPORT jboolean JNICALL LINK(nJoin)(
    JNIEnv* env, jclass, jlong handle, jbyteArray password) {
    auto& s = from(handle);
    try {
        if (!s.controller.rtc || s.joined || !password) return false;
        auto n = env->GetArrayLength(password);
        std::string request = s.target + "@";
        auto offset = request.size();
        request.resize(offset + n);
        struct Wipe {
            volatile char* bytes;
            size_t size;
            ~Wipe() { while (size) bytes[--size] = 0; }
        } wipe{request.data() + offset, static_cast<size_t>(n)};
        env->GetByteArrayRegion(password, 0, n, reinterpret_cast<jbyte*>(request.data() + offset));
        if (env->ExceptionCheck()) return false;
        s.joined = MiniRtcJoinConnection(s.controller.rtc, request.c_str()) == 0;
        return s.joined;
    } catch (...) {
        return false;
    }
}

extern "C" JNIEXPORT jboolean JNICALL LINK(nWindow)(
    JNIEnv* env, jclass, jlong handle, jobject surface, jint generation) {
    auto& s = from(handle);
    // No frame can observe half of a Surface change. Detach also releases the
    // codec's last outstanding output token before Java recycles that Surface.
    s.video.setWindow(nullptr);
    s.width = s.height = 0;
    s.generation = generation;
    if (!surface) return true;
    auto* window = ANativeWindow_fromSurface(env, surface);
    if (!window) return false;
    s.video.setWindow(window);
    return true;
}

extern "C" JNIEXPORT void JNICALL LINK(nRefresh)(JNIEnv*, jclass, jlong handle) {
    auto& s = from(handle);
    if (s.joined && s.secure)
        MiniRtcRequestRemoteVideoKeyFrame(s.controller.rtc, s.target.data(), s.target.size(), display);
}

extern "C" JNIEXPORT jint JNICALL LINK(nFrames)(JNIEnv*, jclass, jlong handle) {
    return from(handle).decoded.exchange(0);
}

extern "C" JNIEXPORT jint JNICALL LINK(nPresented)(JNIEnv*, jclass, jlong handle) {
    return from(handle).presented.exchange(0);
}

extern "C" JNIEXPORT void JNICALL LINK(nDisplayHz)(JNIEnv*, jclass, jlong handle, jint hz) {
    from(handle).video.setDisplayHz(static_cast<int>(hz));
}

extern "C" JNIEXPORT void JNICALL LINK(nVsync)(JNIEnv*, jclass, jlong handle, jlong frameTimeNanos) {
    from(handle).video.vsync(static_cast<int64_t>(frameTimeNanos));
}

extern "C" JNIEXPORT jboolean JNICALL LINK(nSend)(
    JNIEnv* env, jclass, jlong handle, jint stream, jbyteArray data) {
    auto& s = from(handle);
    if (!s.joined || !s.secure || stream < 0 || stream >= 3 || !data) return false;
    auto size = env->GetArrayLength(data);
    auto* bytes = env->GetByteArrayElements(data, nullptr);
    if (!bytes) return false;
    auto result = MiniRtcSendReliableDataFrameToPeer(s.controller.rtc,
        reinterpret_cast<char*>(bytes), size, streams[stream], s.target.data(), s.target.size());
    env->ReleaseByteArrayElements(data, bytes, JNI_ABORT);
    if (stream == 0 && result == 0) s.streaming = true;
    return result == 0;
}

extern "C" JNIEXPORT void JNICALL LINK(nClose)(JNIEnv*, jclass, jlong handle) {
    delete reinterpret_cast<Session*>(handle);
}
