#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sailframe {

enum class PowerAction { lock, restart, shutdown };

std::optional<PowerAction> parse_power_action(std::string_view name);
const char* power_action_name(PowerAction action) noexcept;
bool execute_power_action(PowerAction action) noexcept;

std::string format_mac(const uint8_t bytes[6]);
std::vector<std::string> collect_physical_macs();

} // namespace sailframe
