#include "server.h"
#include "server_store.h"
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <string>

namespace {
bool check(bool condition, const char* message) {
    if (!condition) std::cerr << "FAIL: " << message << '\n';
    return condition;
}
} // namespace

int main() {
    using namespace sailframe;

    if (!check(valid_server_host("signal.example.com") && valid_server_host("192.0.2.10") &&
               !valid_server_host("") && !valid_server_host("-bad.example.com") &&
               !valid_server_host("bad..example.com") && !valid_server_host("bad host"),
               "server host validation")) return 1;

    if (!check(valid_sha256_base64_pin(std::string(43, 'A') + "=") &&
               !valid_sha256_base64_pin("") && !valid_sha256_base64_pin(nullptr) &&
               !valid_sha256_base64_pin("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="),
               "CA pin validation")) return 1;

    if constexpr (has_builtin_servers) {
        const auto& builtins = builtin_server_profiles();
        const auto* primary = find_server_profile("primary");
        const auto* secondary = find_server_profile("secondary");
        if (!check(builtins.size() == 2 && primary && secondary && primary->configured() &&
                   secondary->configured() && primary->endpoint != secondary->endpoint &&
                   valid_sha256_base64_pin(primary->root_pin) &&
                   valid_sha256_base64_pin(secondary->root_pin),
                   "built-in profile inventory")) return 1;
    } else {
        if (!check(builtin_server_profiles().empty() && find_server_profile("primary") == nullptr,
                   "generic build starts without built-in profiles")) return 1;
    }

    const auto folder = std::filesystem::temp_directory_path() /
                        ("SailframeServerStoreTest-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);

    ServerStore store;
    store.load(folder);
    if (!check(store.all().size() == builtin_server_profiles().size(),
               "empty store matches built-in count")) return 1;

    const auto pin = std::string(43, 'A') + "=";
    if (!check(!store.upsert_custom(L"Bad", "bad host", 9090).has_value() &&
               !store.upsert_custom(L"BadPort", "signal.example.com", 70000).has_value() &&
               !store.upsert_custom(L"BadPin", "signal.example.com", 9090, "bad-pin").has_value(),
               "reject invalid custom server inputs")) return 1;

    const auto first_id = store.upsert_custom(L"测试节点", "signal.example.com", 9090);
    if (!check(first_id.has_value() && store.current() && store.current()->id == *first_id &&
               store.current()->uses_system_ca() && store.current()->endpoint == "signal.example.com:9090",
               "upsert system-CA custom server")) return 1;

    const auto second_id = store.upsert_custom(L"私有节点", "backup.example.com", 9443, pin);
    if (!check(second_id.has_value() && *second_id != *first_id &&
               store.current() && store.current()->id == *second_id &&
               !store.current()->uses_system_ca() && store.current()->root_pin == pin,
               "upsert pinned custom server")) return 1;

    // Updating the same host:port updates the existing custom slot instead of duplicating.
    const auto updated_id = store.upsert_custom(L"主测试节点", "signal.example.com", 9090);
    if (!check(updated_id.has_value() && *updated_id == *first_id &&
               store.find(*first_id)->name == L"主测试节点",
               "upsert updates existing host:port cleanly")) return 1;

    if (!check(store.save(folder), "save servers.json")) return 1;

    ServerStore reloaded;
    reloaded.load(folder);
    if (!check(reloaded.current() && reloaded.current()->id == *first_id &&
               reloaded.current()->name == L"主测试节点" &&
               reloaded.find(*second_id) && reloaded.find(*second_id)->root_pin == pin &&
               reloaded.select(*second_id) && reloaded.current()->id == *second_id &&
               !reloaded.select("missing"),
               "reload and switch persisted servers")) return 1;

    if (!check(!reloaded.remove_custom("primary") &&
               reloaded.remove_custom(*second_id) && !reloaded.find(*second_id) &&
               reloaded.remove_custom(*first_id) && !reloaded.find(*first_id),
               "remove custom servers without touching built-ins")) return 1;

    std::filesystem::remove_all(folder);
    std::cout << "PASS: server profile validation, System/Pinned CA, and ServerStore persistence contract.\n";
    return 0;
}
