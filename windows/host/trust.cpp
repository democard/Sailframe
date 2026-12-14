#include "trust.h"
#include "server.h"
#include "identity.h"
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

#pragma comment(lib, "bcrypt.lib")

extern "C" void SailframeSetSignalPin(const unsigned char* bytes);

namespace sailframe {
namespace {
std::string base64(const BYTE* bytes, DWORD count) {
    DWORD size = 0;
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    if (!CryptBinaryToStringA(bytes, count, flags, nullptr, &size))
        throw std::runtime_error("Encode device identity");
    std::string result(size, '\0');
    if (!CryptBinaryToStringA(bytes, count, flags, result.data(), &size))
        throw std::runtime_error("Encode device identity");
    if (size && result[size - 1] == '\0') --size;
    result.resize(size);
    return result;
}

template<size_t N>
bool decode(std::string_view encoded, std::array<BYTE, N>& bytes) {
    if (encoded.size() != (N + 2) / 3 * 4) return false;
    DWORD size = static_cast<DWORD>(N);
    return CryptStringToBinaryA(encoded.data(), static_cast<DWORD>(encoded.size()),
            CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT, bytes.data(), &size, nullptr, nullptr) &&
           size == N && base64(bytes.data(), size) == encoded;
}

struct Key {
    BCRYPT_KEY_HANDLE handle = nullptr;
    ~Key() { if (handle) BCryptDestroyKey(handle); }
};

struct Algorithm {
    BCRYPT_ALG_HANDLE handle = nullptr;
    ~Algorithm() { if (handle) BCryptCloseAlgorithmProvider(handle, 0); }
};

bool import_key(BCRYPT_ALG_HANDLE algorithm, std::string_view encoded, Key& key) {
    std::array<BYTE, 64> coordinates{};
    if (!decode(encoded, coordinates)) return false;
    struct PublicKey {
        BCRYPT_ECCKEY_BLOB header{BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32};
        BYTE coordinates[64];
    } value;
    std::memcpy(value.coordinates, coordinates.data(), coordinates.size());
    return BCryptImportKeyPair(algorithm, nullptr, BCRYPT_ECCPUBLIC_BLOB,
            &key.handle, reinterpret_cast<BYTE*>(&value), sizeof(value), 0) >= 0;
}

bool decode_signature(std::string_view encoded, std::array<BYTE, 64>& raw) {
    if (encoded.empty() || encoded.size() > 128) return false;
    DWORD size = 0;
    if (!CryptStringToBinaryA(encoded.data(), static_cast<DWORD>(encoded.size()),
            CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT, nullptr, &size, nullptr, nullptr) ||
        size < 8 || size > 80) return false;
    std::array<BYTE, 80> der{};
    DWORD actual = static_cast<DWORD>(der.size());
    if (!CryptStringToBinaryA(encoded.data(), static_cast<DWORD>(encoded.size()),
            CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT, der.data(), &actual, nullptr, nullptr) ||
        actual != size || base64(der.data(), actual) != encoded || der[0] != 0x30 || der[1] != actual - 2)
        return false;
    size_t pos = 2;
    for (size_t offset : {size_t{0}, size_t{32}}) {
        if (pos + 2 > actual || der[pos++] != 0x02) return false;
        size_t length = der[pos++];
        const size_t encoded_length = length;
        if (!length || pos + length > actual || (der[pos] & 0x80)) return false;
        size_t start = pos;
        if (length > 1 && der[pos] == 0 && (der[pos + 1] & 0x80)) {
            ++start;
            --length;
        } else if (length > 1 && der[pos] == 0) {
            return false;
        } else if (der[pos] == 0) {
            return false;
        }
        if (length > 32) return false;
        std::memcpy(raw.data() + offset + 32 - length, der.data() + start, length);
        pos += encoded_length;
    }
    return pos == actual;
}

DATA_BLOB blob(const std::string& data) {
    return {static_cast<DWORD>(data.size()),
            reinterpret_cast<BYTE*>(const_cast<char*>(data.data()))};
}

struct LocalBytes : DATA_BLOB {
    LocalBytes() : DATA_BLOB{} {}
    ~LocalBytes() {
        if (pbData) {
            SecureZeroMemory(pbData, cbData);
            LocalFree(pbData);
        }
    }
};
}

bool configure_trust(const ServerProfile& profile) {
    if (!profile.configured()) return false;
    if (profile.root_pin.empty()) {
        SailframeSetSignalPin(nullptr);
        return true;
    }
    std::array<BYTE, 32> pin{};
    if (!valid_sha256_base64_pin(profile.root_pin) || !decode(profile.root_pin, pin))
        return false;
    SailframeSetSignalPin(pin.data());
    return true;
}

bool configure_trust() {
    const auto& profiles = builtin_server_profiles();
    return !profiles.empty() && configure_trust(profiles[0]);
}

bool has_trusted_root(const ServerProfile& profile) {
    if (!profile.configured()) return false;
    if (profile.root_pin.empty()) return true;
    std::array<BYTE, 32> pin{};
    if (!valid_sha256_base64_pin(profile.root_pin) || !decode(profile.root_pin, pin))
        return false;
    CRYPT_HASH_BLOB hash{static_cast<DWORD>(pin.size()), pin.data()};
    for (DWORD location : {CERT_SYSTEM_STORE_CURRENT_USER, CERT_SYSTEM_STORE_LOCAL_MACHINE}) {
        auto store = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
                                   location | CERT_STORE_READONLY_FLAG, L"ROOT");
        if (!store) continue;
        auto cert = CertFindCertificateInStore(store, X509_ASN_ENCODING, 0,
                                               CERT_FIND_SHA256_HASH, &hash, nullptr);
        bool valid = cert && CertVerifyTimeValidity(nullptr, cert->pCertInfo) == 0;
        if (cert) CertFreeCertificateContext(cert);
        CertCloseStore(store, 0);
        if (valid) return true;
    }
    return false;
}

bool has_trusted_root() {
    const auto& profiles = builtin_server_profiles();
    return !profiles.empty() && has_trusted_root(profiles[0]);
}

bool valid_device_key(std::string_view encoded) {
    Algorithm algorithm;
    Key key;
    return BCryptOpenAlgorithmProvider(&algorithm.handle, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) >= 0 &&
           import_key(algorithm.handle, encoded, key);
}

std::string device_key_fingerprint(std::string_view encoded) {
    std::array<BYTE, 64> raw{};
    if (!decode(encoded, raw)) return "UNKNOWN";
    Algorithm algorithm;
    if (BCryptOpenAlgorithmProvider(&algorithm.handle, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return "UNKNOWN";
    DWORD object_size = 0, actual = 0;
    if (BCryptGetProperty(algorithm.handle, BCRYPT_OBJECT_LENGTH,
                          reinterpret_cast<BYTE*>(&object_size), sizeof(object_size), &actual, 0) < 0 ||
        actual != sizeof(object_size)) {
        return "UNKNOWN";
    }
    std::vector<BYTE> object(object_size);
    BCRYPT_HASH_HANDLE hash_handle = nullptr;
    if (BCryptCreateHash(algorithm.handle, &hash_handle, object.data(), object_size, nullptr, 0, 0) < 0)
        return "UNKNOWN";
    std::array<BYTE, 32> digest{};
    const bool ok = BCryptHashData(hash_handle, raw.data(), static_cast<ULONG>(raw.size()), 0) >= 0 &&
                    BCryptFinishHash(hash_handle, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
    BCryptDestroyHash(hash_handle);
    if (!ok) return "UNKNOWN";
    constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(14);
    for (size_t i = 0; i < 6; ++i) {
        if (i == 2 || i == 4) out.push_back('-');
        out.push_back(hex[(digest[i] >> 4) & 0x0f]);
        out.push_back(hex[digest[i] & 0x0f]);
    }
    return out;
}

std::string device_trust_message(std::string_view host, std::string_view controller,
                                 std::string_view nonce, std::string_view key) {
    std::array<BYTE, 32> bytes{};
    if (!valid_id(host) || controller.substr(0, 2) != "C-" ||
        !valid_id(controller.substr(2)) || !decode(nonce, bytes) || !valid_device_key(key))
        throw std::invalid_argument("Invalid device challenge");
    return "Sailframe device trust v1\n" + std::string(host) + "\n" +
           std::string(controller) + "\n" + std::string(nonce) + "\n" + std::string(key);
}

DeviceChallenge::DeviceChallenge(std::string host, std::string controller, std::string key)
    : host_(std::move(host)), controller_(std::move(controller)), key_(std::move(key)) {
    std::array<BYTE, 32> random{};
    if (BCryptGenRandom(nullptr, random.data(), static_cast<ULONG>(random.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
        throw std::runtime_error("Generate device challenge");
    nonce_ = base64(random.data(), static_cast<DWORD>(random.size()));
    (void)device_trust_message(host_, controller_, nonce_, key_);
}

bool DeviceChallenge::verify(std::string_view nonce, std::string_view key,
                             std::string_view signature) {
    if (used_) return false;
    used_ = true;
    std::array<BYTE, 64> signed_bytes{};
    if (nonce != nonce_ || key != key_ || !decode_signature(signature, signed_bytes)) return false;
    auto message = device_trust_message(host_, controller_, nonce_, key_);
    std::array<BYTE, 32> hash{};
    Algorithm ec, algorithm;
    Key public_key;
    if (BCryptOpenAlgorithmProvider(&ec.handle, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) < 0 ||
        !import_key(ec.handle, key_, public_key) ||
        BCryptOpenAlgorithmProvider(&algorithm.handle, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    DWORD object_size = 0, actual = 0;
    if (BCryptGetProperty(algorithm.handle, BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<BYTE*>(&object_size), sizeof(object_size), &actual, 0) < 0 ||
        actual != sizeof(object_size)) return false;
    std::vector<BYTE> object(object_size);
    BCRYPT_HASH_HANDLE hash_handle = nullptr;
    if (BCryptCreateHash(algorithm.handle, &hash_handle, object.data(), object_size,
            nullptr, 0, 0) < 0) return false;
    const bool hashed = BCryptHashData(hash_handle, reinterpret_cast<BYTE*>(message.data()),
            static_cast<ULONG>(message.size()), 0) >= 0 &&
            BCryptFinishHash(hash_handle, hash.data(), static_cast<ULONG>(hash.size()), 0) >= 0;
    BCryptDestroyHash(hash_handle);
    if (!hashed) return false;
    verified_ = BCryptVerifySignature(public_key.handle, nullptr, hash.data(),
            static_cast<ULONG>(hash.size()), signed_bytes.data(),
            static_cast<ULONG>(signed_bytes.size()), 0) >= 0;
    return verified_;
}

DeviceTrustStore::DeviceTrustStore(std::filesystem::path directory, std::string scope) {
    auto name = scope;
    for (char& c : name) if (c == ':') c = '_';
    file_ = directory / ("trusted-devices-" + name + ".bin");
    scope_ = "Sailframe device trust v1|" + scope;
}

std::vector<TrustedDevice> DeviceTrustStore::read() const {
    if (!std::filesystem::exists(file_)) return {};
    const auto length = std::filesystem::file_size(file_);
    if (!length || length > 65536) throw std::runtime_error("Invalid trust record size");
    std::string data(static_cast<size_t>(length), '\0');
    std::ifstream in(file_, std::ios::binary);
    if (!in.read(data.data(), data.size())) throw std::runtime_error("Read device trust");
    auto bytes = blob(data), entropy = blob(scope_);
    LocalBytes clear;
    if (!CryptUnprotectData(&bytes, nullptr, &entropy, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &clear))
        throw std::runtime_error("Open device trust");
    std::string clear_text(reinterpret_cast<const char*>(clear.pbData), clear.cbData);
    struct ScrubText {
        std::string& value;
        ~ScrubText() { if (!value.empty()) SecureZeroMemory(value.data(), value.size()); }
    } scrub{clear_text};
    auto value = nlohmann::json::parse(clear_text, nullptr, false);
    if (!value.is_object() || value.value("version", 0) != 1 ||
        !value.contains("devices") || !value["devices"].is_array() || value["devices"].size() > 64)
        throw std::runtime_error("Invalid device trust record");
    std::vector<TrustedDevice> result;
    for (const auto& device : value["devices"]) {
        if (!device.is_object() || !device.contains("host") || !device["host"].is_string() ||
            !device.contains("key") || !device["key"].is_string())
            throw std::runtime_error("Invalid trusted device");
        std::string host = device["host"], key = device["key"];
        if (!valid_id(host) || !valid_device_key(key)) throw std::runtime_error("Invalid trusted key");
        TrustedDevice item{std::move(host), std::move(key), {}, {}};
        if (device.contains("controller") && device["controller"].is_string()) {
            std::string ctl = device["controller"];
            if (ctl.size() <= 64) item.controller = std::move(ctl);
        }
        if (device.contains("added") && device["added"].is_string()) {
            std::string ts = device["added"];
            if (ts.size() <= 64) item.added = std::move(ts);
        }
        result.push_back(std::move(item));
    }
    return result;
}

void DeviceTrustStore::write(const std::vector<TrustedDevice>& records) const {
    if (records.empty()) {
        clear();
        return;
    }
    nlohmann::json devices = nlohmann::json::array();
    for (const auto& record : records) {
        nlohmann::json entry = {{"host", record.host}, {"key", record.key}};
        if (!record.controller.empty()) entry["controller"] = record.controller;
        if (!record.added.empty()) entry["added"] = record.added;
        devices.push_back(std::move(entry));
    }
    auto data = nlohmann::json{{"version", 1}, {"devices", devices}}.dump();
    struct ScrubDump {
        std::string& value;
        ~ScrubDump() { if (!value.empty()) SecureZeroMemory(value.data(), value.size()); }
    } scrub{data};
    auto bytes = blob(data), entropy = blob(scope_);
    LocalBytes encrypted;
    if (!CryptProtectData(&bytes, nullptr, &entropy, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &encrypted))
        throw std::runtime_error("Seal device trust");
    std::filesystem::create_directories(file_.parent_path());
    auto next = file_;
    next += L".new";
    std::ofstream out(next, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(encrypted.pbData), encrypted.cbData);
    out.close();
    if (!out || !MoveFileExW(next.c_str(), file_.c_str(),
                             MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Save device trust");
}

bool DeviceTrustStore::contains(std::string_view host, std::string_view key) const {
    for (const auto& record : read()) if (record.host == host && record.key == key) return true;
    return false;
}

void DeviceTrustStore::remember(std::string_view host, std::string_view key) const {
    remember(host, key, {});
}

void DeviceTrustStore::remember(std::string_view host, std::string_view key,
                                std::string_view controller) const {
    if (!valid_id(host) || !valid_device_key(key)) throw std::invalid_argument("Invalid trusted key");
    auto records = read();
    for (auto& existing : records) {
        if (existing.host == host && existing.key == key) {
            bool changed = false;
            if (!controller.empty() && controller.size() <= 64 && existing.controller != controller) {
                existing.controller = std::string(controller);
                changed = true;
            }
            if (changed) write(records);
            return;
        }
    }
    if (records.size() >= 64) throw std::runtime_error("Device trust limit reached");
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char ts[32]{};
    std::snprintf(ts, sizeof(ts), "%04u-%02u-%02u %02u:%02u",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    std::string clean_ctl;
    if (!controller.empty() && controller.size() <= 64) clean_ctl = std::string(controller);
    records.push_back({std::string(host), std::string(key), std::move(clean_ctl), ts});
    write(records);
}

std::vector<TrustedDevice> DeviceTrustStore::list() const {
    return read();
}

size_t DeviceTrustStore::remove(const std::vector<std::pair<std::string, std::string>>& targets) const {
    if (targets.empty()) return 0;
    auto records = read();
    const size_t before = records.size();
    records.erase(std::remove_if(records.begin(), records.end(), [&](const TrustedDevice& item) {
        return std::any_of(targets.begin(), targets.end(), [&](const auto& t) {
            return item.host == t.first && item.key == t.second;
        });
    }), records.end());
    const size_t removed = before - records.size();
    if (removed > 0) write(records);
    return removed;
}

void DeviceTrustStore::clear() const {
    std::filesystem::remove(file_);
    auto next = file_;
    next += L".new";
    std::filesystem::remove(next);
}

std::vector<TrustedDevice> list_device_trust(const ServerProfile& profile) {
    return DeviceTrustStore(app_directory(), profile.endpoint).list();
}

size_t remove_device_trust(const ServerProfile& profile,
                           const std::vector<std::pair<std::string, std::string>>& targets) {
    return DeviceTrustStore(app_directory(), profile.endpoint).remove(targets);
}

void clear_device_trust(const ServerProfile& profile) {
    DeviceTrustStore(app_directory(), profile.endpoint).clear();
}

void clear_device_trust() {
    const auto& profiles = builtin_server_profiles();
    if (!profiles.empty()) clear_device_trust(profiles[0]);
}
} // namespace sailframe
