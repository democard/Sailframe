#pragma once

#include "server.h"
#include <windows.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sailframe {

namespace detail {
inline std::string trim_ascii(std::string_view value) {
    std::size_t start = 0;
    while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) ++start;
    std::size_t end = value.size();
    while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1]))) --end;
    return std::string(value.substr(start, end - start));
}

inline std::wstring trim_wide(std::wstring_view value) {
    std::size_t start = 0;
    while (start < value.size() && (value[start] == L' ' || value[start] == L'\t' ||
                                    value[start] == L'\r' || value[start] == L'\n'))
        ++start;
    std::size_t end = value.size();
    while (end > start && (value[end - 1] == L' ' || value[end - 1] == L'\t' ||
                           value[end - 1] == L'\r' || value[end - 1] == L'\n'))
        --end;
    return std::wstring(value.substr(start, end - start));
}

inline std::string wide_to_utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()),
                                          nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return {};
    std::string out(bytes, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), bytes, nullptr, nullptr);
    return out;
}

inline std::wstring utf8_to_wide(std::string_view text) {
    if (text.empty()) return {};
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()),
                                          nullptr, 0);
    if (chars <= 0) return {};
    std::wstring out(chars, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), out.data(), chars);
    return out;
}

inline bool valid_custom_id(std::string_view id) {
    if (id.empty() || id.size() > 64) return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '-' || c == '_';
    });
}
} // namespace detail

class ServerStore {
public:
    ServerStore() = default;

    void load(const std::filesystem::path& directory) {
        custom_.clear();
        selected_id_.clear();

        const auto json_path = directory / L"servers.json";
        if (std::filesystem::exists(json_path)) {
            try {
                std::ifstream input(json_path, std::ios::binary);
                nlohmann::json root;
                input >> root;
                if (root.contains("selected") && root.at("selected").is_string()) {
                    selected_id_ = root.at("selected").get<std::string>();
                }
                if (root.contains("custom") && root.at("custom").is_array()) {
                    for (const auto& entry : root.at("custom")) {
                        if (!entry.is_object()) continue;
                        const auto id = detail::trim_ascii(entry.value("id", ""));
                        const auto host = detail::trim_ascii(entry.value("host", ""));
                        const int port = entry.value("port", 0);
                        const auto pin = detail::trim_ascii(entry.value("root_pin", ""));
                        const auto utf8_name = entry.value("name", "");
                        if (!detail::valid_custom_id(id) || id == "primary" || id == "secondary")
                            continue;
                        if (!valid_server_host(host) || port < 1 || port > 65535) continue;
                        if (!pin.empty() && !valid_sha256_base64_pin(pin)) continue;
                        if (find_custom(id)) continue;
                        auto name = detail::trim_wide(detail::utf8_to_wide(utf8_name));
                        custom_.push_back(make_server_profile(id, std::move(name), host, port, pin, false));
                    }
                }
            } catch (...) {}
        } else {
            try {
                std::ifstream legacy(directory / L"server-profile.txt", std::ios::binary);
                std::string legacy_id;
                if (legacy >> legacy_id) selected_id_ = legacy_id;
            } catch (...) {}
        }

        if (!selected_id_.empty() && !find(selected_id_)) selected_id_.clear();
        if (selected_id_.empty()) {
            const auto profiles = all();
            if (!profiles.empty()) selected_id_ = profiles.front().id;
        }
    }

    bool save(const std::filesystem::path& directory) const {
        try {
            std::filesystem::create_directories(directory);
            nlohmann::json custom_json = nlohmann::json::array();
            for (const auto& profile : custom_) {
                custom_json.push_back({
                    {"id", profile.id},
                    {"name", detail::wide_to_utf8(profile.name)},
                    {"host", profile.host},
                    {"port", profile.port},
                    {"root_pin", profile.root_pin},
                });
            }
            const nlohmann::json root = {
                {"version", 1},
                {"selected", selected_id_},
                {"custom", std::move(custom_json)},
            };
            const auto path = directory / L"servers.json";
            auto temp = path;
            temp += L".new";
            {
                std::ofstream output(temp, std::ios::binary | std::ios::trunc);
                const auto encoded = root.dump(2);
                output.write(encoded.data(), static_cast<std::streamsize>(encoded.size()));
                output.close();
                if (!output) return false;
            }
            return MoveFileExW(temp.c_str(), path.c_str(),
                               MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
        } catch (...) {
            return false;
        }
    }

    std::vector<ServerProfile> all() const {
        std::vector<ServerProfile> result = builtin_server_profiles();
        result.insert(result.end(), custom_.begin(), custom_.end());
        return result;
    }

    std::optional<ServerProfile> find(std::string_view id) const {
        for (const auto& profile : builtin_server_profiles())
            if (profile.id == id) return profile;
        if (const auto* profile = find_custom(id)) return *profile;
        return std::nullopt;
    }

    std::optional<ServerProfile> current() const {
        if (!selected_id_.empty()) {
            if (auto found = find(selected_id_)) return found;
        }
        const auto profiles = all();
        if (!profiles.empty()) return profiles.front();
        return std::nullopt;
    }

    bool select(std::string_view id) {
        if (!find(id)) return false;
        selected_id_ = std::string(id);
        return true;
    }

    std::optional<std::string> upsert_custom(std::wstring name, std::string host, int port,
                                             std::string root_pin = {}) {
        host = detail::trim_ascii(host);
        root_pin = detail::trim_ascii(root_pin);
        name = detail::trim_wide(name);
        if (!valid_server_host(host) || port < 1 || port > 65535) return std::nullopt;
        if (!root_pin.empty() && !valid_sha256_base64_pin(root_pin)) return std::nullopt;

        const std::string endpoint = host + ":" + std::to_string(port);
        for (auto& existing : custom_) {
            if (existing.endpoint == endpoint) {
                existing = make_server_profile(existing.id, std::move(name), host, port,
                                               std::move(root_pin), false);
                selected_id_ = existing.id;
                return existing.id;
            }
        }

        int next_index = 1;
        std::string id;
        do {
            id = "custom-" + std::to_string(next_index++);
        } while (find(id));

        custom_.push_back(make_server_profile(id, std::move(name), std::move(host), port,
                                              std::move(root_pin), false));
        selected_id_ = id;
        return id;
    }

    bool remove_custom(std::string_view id) {
        const auto it = std::find_if(custom_.begin(), custom_.end(),
                                     [id](const ServerProfile& p) { return p.id == id; });
        if (it == custom_.end()) return false;
        const bool removed_selected = (selected_id_ == it->id);
        custom_.erase(it);
        if (removed_selected) {
            const auto remaining = all();
            selected_id_ = remaining.empty() ? std::string{} : remaining.front().id;
        }
        return true;
    }

private:
    const ServerProfile* find_custom(std::string_view id) const {
        for (const auto& profile : custom_)
            if (profile.id == id) return &profile;
        return nullptr;
    }

    std::vector<ServerProfile> custom_;
    std::string selected_id_;
};

} // namespace sailframe
