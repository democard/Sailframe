#pragma once
#include <filesystem>
#include <string>
#include <string_view>
#include "server.h"
#include <utility>
#include <vector>

namespace sailframe {
// Install the build profile's CA policy before loading any peer.
bool configure_trust(const ServerProfile& profile);
bool has_trusted_root(const ServerProfile& profile);
// Preserve the original default-profile entry points for existing host tests.
bool configure_trust();
bool has_trusted_root();

// Device trust is separate from the signalling password and server CA policy.
// Keys are P-256 X || Y (64 bytes), encoded as canonical Base64.
bool valid_device_key(std::string_view key);
std::string device_key_fingerprint(std::string_view key);
std::string device_trust_message(std::string_view host, std::string_view controller,
                                 std::string_view nonce, std::string_view key);

struct TrustedDevice {
    std::string host;
    std::string key;
    std::string controller;
    std::string added;
};

// A fresh, one-use challenge bound to both RTC identities and the advertised key.
class DeviceChallenge {
public:
    DeviceChallenge(std::string host, std::string controller, std::string key);
    const std::string& nonce() const { return nonce_; }
    const std::string& key() const { return key_; }
    bool verify(std::string_view nonce, std::string_view key, std::string_view signature);
    bool verified() const { return verified_; }
private:
    std::string host_, controller_, nonce_, key_;
    bool used_ = false, verified_ = false;
};

// Account-bound, DPAPI-authenticated records scoped to the signalling endpoint
// AND the PC's current registration. Changing either requires local consent again.
class DeviceTrustStore {
public:
    DeviceTrustStore(std::filesystem::path directory, std::string scope);
    bool contains(std::string_view host, std::string_view key) const;
    void remember(std::string_view host, std::string_view key) const;
    void remember(std::string_view host, std::string_view key, std::string_view controller) const;
    std::vector<TrustedDevice> list() const;
    size_t remove(const std::vector<std::pair<std::string, std::string>>& targets) const;
    void clear() const;
private:
    std::vector<TrustedDevice> read() const;
    void write(const std::vector<TrustedDevice>& records) const;
    std::filesystem::path file_;
    std::string scope_;
};
std::vector<TrustedDevice> list_device_trust(const ServerProfile& profile);
size_t remove_device_trust(const ServerProfile& profile,
                           const std::vector<std::pair<std::string, std::string>>& targets);
void clear_device_trust(const ServerProfile& profile);
void clear_device_trust();
} // namespace sailframe
