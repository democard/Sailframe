#pragma once
#include <windows.h>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace sailframe {
using Packet = nlohmann::json;
bool tablet_hello(const Packet& packet);
Packet host_info(RECT bounds, bool touch);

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
    Packet reply(bool applied) const;
};
std::optional<VideoRequest> read_settings(const Packet& packet);
std::optional<bool> read_privacy_screen(const Packet& packet);
Packet privacy_screen_state(bool enabled, bool accepted = true);
} // namespace sailframe
