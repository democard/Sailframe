#pragma once
#include "power_control.h"
#include <windows.h>
#include <nlohmann/json.hpp>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sailframe {
using Packet = nlohmann::json;
bool tablet_hello(const Packet& packet);
Packet host_info(RECT bounds, bool touch, const std::vector<std::string>& wol_macs = {});

std::optional<std::string> tablet_device_key(const Packet& hello);
Packet device_challenge(std::string_view host, std::string_view controller,
                        std::string_view nonce, std::string_view key);
struct DeviceProof {
    std::string nonce, key, signature;
};
std::optional<DeviceProof> read_device_proof(const Packet& packet);

struct VideoRequest {
    int quality, encoder_fps, capture_fps, preference;
    uint32_t id;
    bool ordered = false;
    Packet reply(bool applied) const;
};
std::optional<VideoRequest> read_settings(const Packet& packet);

// Owned by one session worker. Only peers opting into ordered requests use
// serial arithmetic; older clients can choose unrelated IDs.
class VideoSettings {
public:
    enum class Result { accepted, rejected, unavailable };
    explicit VideoSettings(VideoRequest initial, bool limit_set)
        : current_(initial), limit_set_(limit_set) {}
    Result apply(const VideoRequest& request,
                 const std::function<bool(const VideoRequest&)>& configure,
                 const std::function<bool(int)>& limit,
                 const std::function<bool(int)>& capture);
private:
    VideoRequest current_;
    bool limit_set_;
    std::optional<VideoRequest> last_;
    Result last_result_ = Result::rejected;
};

struct AudioControl {
    bool audio_enabled;
    bool host_muted;
};
std::optional<AudioControl> read_audio_control(const Packet& packet);
Packet audio_state(bool audio_enabled, bool host_muted, bool accepted = true);
std::optional<bool> read_privacy_screen(const Packet& packet);
Packet privacy_screen_state(bool enabled, bool accepted = true);
std::optional<PowerAction> read_power_control(const Packet& packet);
Packet power_state(PowerAction action, bool accepted);
} // namespace sailframe
