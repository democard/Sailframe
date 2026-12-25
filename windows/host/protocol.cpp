#include "protocol.h"
#include "streams.h"

namespace sailframe {
namespace {
// Check before narrowing, including oversized unsigned JSON numbers.
int64_t number(const Packet& object, const char* key) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer() || *it < 0 || *it > UINT32_MAX)
        return -1;
    return it->get<int64_t>();
}
} // namespace

bool tablet_hello(const Packet& packet) {
    if (!packet.is_object()) return false;
    auto info = packet.find("host_info");
    if (number(packet, "type") != 3 || info == packet.end() || !info->is_object()) return false;
    auto platform = info->find("platform");
    return platform != info->end() && platform->is_string() && *platform == "android";
}

std::optional<std::string> tablet_device_key(const Packet& hello) {
    if (!tablet_hello(hello)) return {};
    auto info = hello.find("host_info");
    auto trust = info->find("device_trust");
    if (trust == info->end()) return {};
    if (!trust->is_object() || number(*trust, "version") != 1) return std::string{};
    auto key = trust->find("public_key");
    if (key == trust->end() || !key->is_string()) return std::string{};
    auto value = key->get<std::string>();
    if (value.size() != 88) return std::string{};
    return value;
}

Packet device_challenge(std::string_view host, std::string_view controller,
                        std::string_view nonce, std::string_view key) {
    return {{"type", "device_trust_challenge"}, {"version", 1}, {"host_id", std::string(host)},
            {"controller_id", std::string(controller)}, {"nonce", std::string(nonce)},
            {"public_key", std::string(key)}};
}

std::optional<DeviceProof> read_device_proof(const Packet& packet) {
    if (!packet.is_object() || !packet.contains("type") || packet.at("type") != "device_trust_proof" ||
        number(packet, "version") != 1) return {};
    for (const auto* field : {"nonce", "public_key", "signature"})
        if (!packet.contains(field) || !packet.at(field).is_string()) return {};
    DeviceProof result{packet.at("nonce").get<std::string>(),
                       packet.at("public_key").get<std::string>(),
                       packet.at("signature").get<std::string>()};
    if (result.nonce.size() != 44 || result.key.size() != 88 ||
        result.signature.size() < 12 || result.signature.size() > 108) return {};
    return result;
}

Packet host_info(RECT bounds, bool touch, const std::vector<std::string>& wol_macs) {
    Packet screen{{"name", display_stream}, {"left", bounds.left}, {"top", bounds.top},
                  {"right", bounds.right}, {"bottom", bounds.bottom}};
    Packet info{{"host_name", "Sailframe"}, {"platform", "windows"},
                {"display_num", 1}, {"displays", Packet::array({screen})},
                {"supports_native_touch", touch}, {"supports_text_input", true},
                {"supports_cursor_image", true}, {"supports_video_settings", true},
                {"supports_high_frame_rate", true}, {"supports_capture_fps", true},
                {"supports_ordered_video_settings", true},
                {"supports_device_trust", true}, {"supports_privacy_screen", true},
                {"supports_audio", true}, {"supports_host_mute", true},
                {"supports_file_transfer", true}, {"supports_power_control", true},
                {"wol_macs", wol_macs}};
    return {{"type", 3}, {"host_info", std::move(info)}};
}

std::optional<VideoRequest> read_settings(const Packet& packet) {
    auto it = packet.find("video_settings");
    if (number(packet, "type") != 11 || it == packet.end()) return {};
    const auto quality = number(*it, "quality");
    const auto rate = number(*it, "frame_rate");
    const auto id = number(*it, "request_id");
    // Older clients omitted the preference and historically asked for detail.
    // New Sailframe clients explicitly choose smoothness with preference 0.
    const auto preference = it->contains("preference") ? number(*it, "preference") : 1;
    // Older tablets only send a supported codec rate. New ones additionally
    // tell the frame pump when to sample, without changing the codec contract.
    const auto cap = it->contains("capture_fps") ? number(*it, "capture_fps") : rate;
    if (quality < 0 || quality > 2 || preference < 0 || preference > 2 ||
        id < 1 || cap < 1 || cap > rate ||
        (rate != 30 && rate != 60 && rate != 120 && rate != 144)) return {};
    const auto ordered = it->find("ordered");
    if (ordered != it->end() && !ordered->is_boolean()) return {};
    return VideoRequest{int(quality), int(rate), int(cap), int(preference), uint32_t(id),
                        ordered != it->end() && ordered->get<bool>()};
}

VideoSettings::Result VideoSettings::apply(const VideoRequest& request,
        const std::function<bool(const VideoRequest&)>& configure,
        const std::function<bool(int)>& limit, const std::function<bool(int)>& capture) {
    const auto same_codec = [&](const VideoRequest& previous) {
        return previous.quality == request.quality && previous.encoder_fps == request.encoder_fps &&
               previous.preference == request.preference;
    };
    if (last_) {
        if (!request.ordered) return Result::rejected;
        const uint32_t distance = request.id - last_->id;
        if (distance == 0)
            return same_codec(*last_) && request.capture_fps == last_->capture_fps
                   ? last_result_ : Result::rejected;
        if (distance >= 0x80000000u) return Result::rejected;
    }
    if (request.ordered) last_ = request;
    last_result_ = Result::rejected;
    const bool change_codec = !same_codec(current_);
    if (change_codec && !configure(request)) return last_result_;
    if (!limit_set_ || request.quality != current_.quality) {
        if (!limit(request.quality)) {
            // The old limit is still in effect. Restore the encoder before
            // rejecting; never acknowledge a partially applied configuration.
            if (change_codec && !configure(current_)) last_result_ = Result::unavailable;
            return last_result_;
        }
        limit_set_ = true;
    }
    // A valid rate is rejected by FramePump only after shutdown.
    if (request.capture_fps != current_.capture_fps && !capture(request.capture_fps))
        return last_result_ = Result::unavailable;
    current_ = request;
    return last_result_ = Result::accepted;
}

Packet VideoRequest::reply(bool applied) const {
    Packet settings{{"request_id", id}, {"quality", quality}, {"frame_rate", encoder_fps},
                    {"capture_fps", capture_fps}, {"preference", preference}, {"accepted", applied}};
    return {{"type", 12}, {"video_settings", std::move(settings)}};
}

std::optional<AudioControl> read_audio_control(const Packet& packet) {
    if (!packet.is_object()) return {};
    auto type = packet.find("type");
    auto enabled = packet.find("audio_enabled");
    auto muted = packet.find("host_muted");
    if (type == packet.end() || !type->is_string() || *type != "audio_control" ||
        enabled == packet.end() || !enabled->is_boolean() ||
        muted == packet.end() || !muted->is_boolean()) {
        return {};
    }
    return AudioControl{enabled->get<bool>(), muted->get<bool>()};
}

Packet audio_state(bool audio_enabled, bool host_muted, bool accepted) {
    return {{"type", "audio_state"},
            {"audio_enabled", audio_enabled},
            {"host_muted", host_muted},
            {"accepted", accepted}};
}

std::optional<bool> read_privacy_screen(const Packet& packet) {
    if (!packet.is_object()) return {};
    auto type = packet.find("type");
    auto enabled = packet.find("enabled");
    if (type == packet.end() || !type->is_string() || *type != "privacy_screen" ||
        enabled == packet.end() || !enabled->is_boolean()) {
        return {};
    }
    return enabled->get<bool>();
}

Packet privacy_screen_state(bool enabled, bool accepted) {
    return {{"type", "privacy_screen_state"}, {"enabled", enabled}, {"accepted", accepted}};
}

std::optional<PowerAction> read_power_control(const Packet& packet) {
    if (!packet.is_object()) return {};
    auto type = packet.find("type");
    auto action = packet.find("action");
    if (type == packet.end() || !type->is_string() || *type != "power_control" ||
        action == packet.end() || !action->is_string()) {
        return {};
    }
    return parse_power_action(action->get<std::string>());
}

Packet power_state(PowerAction action, bool accepted) {
    return {{"type", "power_state"},
            {"action", power_action_name(action)},
            {"accepted", accepted}};
}
} // namespace sailframe
