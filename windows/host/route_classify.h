#pragma once

#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>

namespace sailframe {

enum class DirectRouteTier : int { Generic = 0, Lan = 3, WanP2p = 4 };

namespace route_detail {

inline std::string_view extract_host_ip(std::string_view endpoint) {
    if (endpoint.empty()) return {};
    if (endpoint.front() == '[') {
        const auto close = endpoint.find(']');
        if (close == std::string_view::npos || close <= 1) return {};
        auto inner = endpoint.substr(1, close - 1);
        const auto zone = inner.find('%');
        if (zone != std::string_view::npos) inner = inner.substr(0, zone);
        return inner;
    }
    const auto first_colon = endpoint.find(':');
    const auto last_colon = endpoint.rfind(':');
    if (first_colon != std::string_view::npos && first_colon == last_colon) {
        endpoint = endpoint.substr(0, last_colon);
    }
    const auto zone = endpoint.find('%');
    if (zone != std::string_view::npos) endpoint = endpoint.substr(0, zone);
    return endpoint;
}

inline std::optional<std::array<std::uint8_t, 4>> parse_ipv4(std::string_view text) {
    if (text.empty()) return std::nullopt;
    std::array<std::uint8_t, 4> bytes{};
    std::size_t pos = 0;
    for (int part = 0; part < 4; ++part) {
        if (pos >= text.size()) return std::nullopt;
        int val = 0;
        int digits = 0;
        while (pos < text.size() && text[pos] != '.') {
            const unsigned char c = static_cast<unsigned char>(text[pos]);
            if (!std::isdigit(c)) return std::nullopt;
            if (digits == 1 && val == 0) return std::nullopt;
            val = val * 10 + (c - '0');
            if (val > 255) return std::nullopt;
            ++digits;
            ++pos;
        }
        if (digits == 0) return std::nullopt;
        bytes[part] = static_cast<std::uint8_t>(val);
        if (part < 3) {
            if (pos >= text.size() || text[pos] != '.') return std::nullopt;
            ++pos;
        } else if (pos != text.size()) {
            return std::nullopt;
        }
    }
    return bytes;
}

inline std::optional<std::array<std::uint8_t, 16>> parse_ipv6(std::string_view text) {
    if (text.size() < 2) return std::nullopt;
    std::array<std::uint8_t, 16> out{};
    const auto dcolon = text.find("::");
    if (dcolon != std::string_view::npos && text.find("::", dcolon + 2) != std::string_view::npos)
        return std::nullopt;

    auto parse_side = [](std::string_view side, std::array<std::uint16_t, 8>& groups, int& count,
                         bool allow_v4_tail) -> bool {
        count = 0;
        if (side.empty()) return true;
        std::size_t pos = 0;
        while (pos <= side.size()) {
            const auto next = side.find(':', pos);
            const auto token =
                next == std::string_view::npos ? side.substr(pos) : side.substr(pos, next - pos);
            if (token.empty()) return false;
            if (next == std::string_view::npos && allow_v4_tail &&
                token.find('.') != std::string_view::npos) {
                const auto v4 = parse_ipv4(token);
                if (!v4 || count + 2 > 8) return false;
                groups[count++] = static_cast<std::uint16_t>(((*v4)[0] << 8) | (*v4)[1]);
                groups[count++] = static_cast<std::uint16_t>(((*v4)[2] << 8) | (*v4)[3]);
                return true;
            }
            if (token.size() > 4 || count >= 8) return false;
            std::uint16_t val = 0;
            for (char ch : token) {
                std::uint16_t nibble = 0;
                if (ch >= '0' && ch <= '9') nibble = static_cast<std::uint16_t>(ch - '0');
                else if (ch >= 'a' && ch <= 'f') nibble = static_cast<std::uint16_t>(ch - 'a' + 10);
                else if (ch >= 'A' && ch <= 'F') nibble = static_cast<std::uint16_t>(ch - 'A' + 10);
                else return false;
                val = static_cast<std::uint16_t>((val << 4) | nibble);
            }
            groups[count++] = val;
            if (next == std::string_view::npos) break;
            pos = next + 1;
            if (pos == side.size()) return false;
        }
        return true;
    };

    std::array<std::uint16_t, 8> head{}, tail{};
    int head_n = 0, tail_n = 0;
    if (dcolon == std::string_view::npos) {
        if (!parse_side(text, head, head_n, true) || head_n != 8) return std::nullopt;
    } else {
        const auto left = text.substr(0, dcolon);
        const auto right = text.substr(dcolon + 2);
        if (!parse_side(left, head, head_n, false) || !parse_side(right, tail, tail_n, true))
            return std::nullopt;
        if (head_n + tail_n >= 8) return std::nullopt;
    }

    std::array<std::uint16_t, 8> combined{};
    for (int i = 0; i < head_n; ++i) combined[i] = head[i];
    const int tail_start = 8 - tail_n;
    for (int i = 0; i < tail_n; ++i) combined[tail_start + i] = tail[i];
    for (int i = 0; i < 8; ++i) {
        out[i * 2] = static_cast<std::uint8_t>((combined[i] >> 8) & 0xff);
        out[i * 2 + 1] = static_cast<std::uint8_t>(combined[i] & 0xff);
    }
    return out;
}

inline bool is_lan_ipv4(const std::array<std::uint8_t, 4>& ip) {
    if (ip[0] == 127 || ip[0] == 10) return true;
    if (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) return true;
    if (ip[0] == 192 && ip[1] == 168) return true;
    if (ip[0] == 169 && ip[1] == 254) return true;
    return false;
}

inline bool is_loopback_ipv6(const std::array<std::uint8_t, 16>& ip) {
    for (int i = 0; i < 15; ++i)
        if (ip[i] != 0) return false;
    return ip[15] == 1;
}

inline bool is_link_local_ipv6(const std::array<std::uint8_t, 16>& ip) {
    return ip[0] == 0xfe && (ip[1] & 0xc0) == 0x80;
}

inline bool is_tailscale_ula(const std::array<std::uint8_t, 16>& ip) {
    // fd7a:115c:a1e0::/48
    return ip[0] == 0xfd && ip[1] == 0x7a && ip[2] == 0x11 &&
           ip[3] == 0x5c && ip[4] == 0xa1 && ip[5] == 0xe0;
}

inline bool is_lan_ula(const std::array<std::uint8_t, 16>& ip) {
    return (ip[0] & 0xfe) == 0xfc && !is_tailscale_ula(ip);
}

} // namespace route_detail

inline DirectRouteTier classify_direct_route(std::string_view local_endpoint,
                                             std::string_view remote_endpoint) {
    const auto remote_ip = route_detail::extract_host_ip(remote_endpoint);
    if (remote_ip.empty()) return DirectRouteTier::Generic;

    if (const auto v4 = route_detail::parse_ipv4(remote_ip)) {
        return route_detail::is_lan_ipv4(*v4) ? DirectRouteTier::Lan : DirectRouteTier::WanP2p;
    }

    if (const auto v6 = route_detail::parse_ipv6(remote_ip)) {
        if (route_detail::is_loopback_ipv6(*v6) || route_detail::is_link_local_ipv6(*v6) ||
            route_detail::is_lan_ula(*v6)) {
            return DirectRouteTier::Lan;
        }
        if (route_detail::is_tailscale_ula(*v6)) return DirectRouteTier::WanP2p;
        const auto local_ip = route_detail::extract_host_ip(local_endpoint);
        if (const auto local_v6 = route_detail::parse_ipv6(local_ip)) {
            if (std::memcmp(local_v6->data(), v6->data(), 8) == 0)
                return DirectRouteTier::Lan;
        }
        return DirectRouteTier::WanP2p;
    }

    return DirectRouteTier::Generic;
}

} // namespace sailframe
