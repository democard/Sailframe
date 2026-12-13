#pragma once
#include "server.h"
#include <string_view>

namespace sailframe {
enum class ServerSelectionResult { unchanged, changed, rejected };

// Keeps the selected configured profile in memory only after persistence succeeds.
class ServerSelection {
public:
    const ServerProfile& current() const { return *current_; }

    bool restore(std::string_view id) {
        if (const auto* profile = find_server_profile(id)) {
            current_ = profile;
            return true;
        }
        return false;
    }

    template <typename Confirm, typename Persist>
    ServerSelectionResult select(std::string_view id, bool confirmation_required,
                                 Confirm&& confirm, Persist&& persist) {
        const auto* next = find_server_profile(id);
        if (!next) return ServerSelectionResult::rejected;
        if (next == current_) return ServerSelectionResult::unchanged;
        if (confirmation_required && !confirm(*next))
            return ServerSelectionResult::rejected;
        if (!persist(*next)) return ServerSelectionResult::rejected;
        current_ = next;
        return ServerSelectionResult::changed;
    }

private:
    const ServerProfile* current_ = &server_profiles[0];
};
} // namespace sailframe
