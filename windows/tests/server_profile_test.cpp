#include "server.h"
#include "server_selection.h"
#include <iostream>
#include <string>
#include <string_view>

namespace {
bool check(bool condition, const char* message) {
    if (!condition) std::cerr << "FAIL: " << message << '\n';
    return condition;
}
}

int main() {
    using namespace sailframe;
    const auto* primary = find_server_profile("primary");
    const auto* secondary = find_server_profile("secondary");
    if (!check(server_profile_count == 2 && primary && secondary &&
               find_server_profile("unknown") == nullptr &&
               primary->host && *primary->host && primary->port > 0 && primary->port <= 65535 &&
               secondary->host && *secondary->host && secondary->port > 0 && secondary->port <= 65535 &&
               std::string_view(primary->endpoint) != secondary->endpoint &&
               valid_sha256_base64_pin(primary->root_pin) &&
               valid_sha256_base64_pin(secondary->root_pin),
               "profile inventory or explicit CA pin validity")) return 1;
    if (!check(!valid_sha256_base64_pin("") && !valid_sha256_base64_pin(nullptr) &&
               !valid_sha256_base64_pin("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="),
               "missing, empty, and short CA pins must be invalid")) return 1;

    ServerSelection selection;
    if (!check(selection.current().id == std::string_view("primary"),
               "default server must remain primary")) return 1;
    if (!check(selection.restore("secondary") && selection.current().id == std::string_view("secondary"),
               "restore saved secondary selection")) return 1;
    if (!check(!selection.restore("unknown") && selection.current().id == std::string_view("secondary"),
               "unknown saved selection must not replace current profile")) return 1;

    std::string persisted_id;
    int confirmations = 0;
    int saves = 0;
    bool persistence_saw_previous_selection = false;
    auto persist = [&](const ServerProfile& profile) {
        ++saves;
        persistence_saw_previous_selection =
                selection.current().id == std::string_view("secondary");
        if (!persistence_saw_previous_selection) return false;
        persisted_id = profile.id;
        return true;
    };
    auto confirm = [&](const ServerProfile&) {
        ++confirmations;
        return false;
    };
    const auto switched = selection.select("primary", false, confirm, persist);
    if (!check(switched == ServerSelectionResult::changed &&
               selection.current().id == std::string_view("primary") &&
               persisted_id == "primary" && saves == 1 && confirmations == 0 &&
               persistence_saw_previous_selection,
               "switch persists before updating selection without unnecessary confirmation")) return 1;

    ServerSelection restored;
    if (!check(restored.restore(persisted_id) &&
               restored.current().id == std::string_view("primary"),
               "persisted selection restores in a fresh instance")) return 1;

    const auto denied = restored.select("secondary", true, confirm, persist);
    if (!check(denied == ServerSelectionResult::rejected &&
               restored.current().id == std::string_view("primary") && saves == 1,
               "declined active-session switch must not persist or change selection")) return 1;

    const auto failed_save = restored.select("secondary", true,
            [](const ServerProfile&) { return true; },
            [](const ServerProfile&) { return false; });
    if (!check(failed_save == ServerSelectionResult::rejected &&
               restored.current().id == std::string_view("primary"),
               "failed persistence must leave current selection unchanged")) return 1;

    const auto unchanged = restored.select("primary", true,
            [](const ServerProfile&) { return false; },
            [](const ServerProfile&) { return false; });
    if (!check(unchanged == ServerSelectionResult::unchanged &&
               restored.current().id == std::string_view("primary"),
               "selecting current profile is a no-op")) return 1;
    if (!check(restored.select("unknown", false,
            [](const ServerProfile&) { return true; },
            [](const ServerProfile&) { return true; }) == ServerSelectionResult::rejected,
            "unknown server selection must be rejected")) return 1;

    std::cout << "PASS: profiles, CA pin validity, and server selection persistence contract.\n";
    return 0;
}
