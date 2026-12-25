#include "host/identity.h"
#include "host/network_guard.h"
#include "host/power_control.h"
#include "host/privacy_screen.h"
#include "host/protocol.h"
#include "host/reconnect.h"
#include "host/room.h"
#include "host/route_classify.h"
#include "host/trust.h"
#include <bcrypt.h>
#include <wincrypt.h>
#include <array>
#include <fstream>
#include <iterator>
#include <iostream>
#include <vector>

using namespace sailframe;
using Clock = std::chrono::steady_clock;

namespace {
void check(bool success, const char* reason) {
    if (!success) throw std::runtime_error(reason);
}

void identity() {
    auto folder = std::filesystem::temp_directory_path() /
                  ("SailframeTest-" + std::to_string(GetCurrentProcessId()));
    check(std::filesystem::create_directory(folder), "test directory");
    IdentityStore one(folder, "one.test:1"), two(folder, "two.test:2");
    check(one.load().empty(), "unexpected registration");
    std::string sample = "000000001@" + std::to_string(GetTickCount64());
    one.save(sample);
    check(one.load() == sample && two.load().empty(), "identity scope");
    one.save(sample + "x");
    check(one.load() == sample + "x", "identity rotation");
    std::filesystem::remove(folder / "pc-one.test_1.bin");
    std::filesystem::remove(folder);
}

std::string encode_base64(const BYTE* bytes, DWORD length) {
    DWORD count = 0;
    check(CryptBinaryToStringA(bytes, length, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                               nullptr, &count), "base64 size");
    std::string result(count, '\0');
    check(CryptBinaryToStringA(bytes, length, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                               result.data(), &count), "base64 encode");
    if (count && result[count - 1] == '\0') --count;
    result.resize(count);
    return result;
}

std::vector<BYTE> der_signature(const BYTE* raw) {
    std::vector<BYTE> content;
    for (size_t offset : {size_t{0}, size_t{32}}) {
        size_t start = offset;
        while (start < offset + 31 && raw[start] == 0) ++start;
        size_t length = offset + 32 - start;
        content.push_back(0x02);
        content.push_back(static_cast<BYTE>(length + ((raw[start] & 0x80) ? 1 : 0)));
        if (raw[start] & 0x80) content.push_back(0);
        content.insert(content.end(), raw + start, raw + offset + 32);
    }
    std::vector<BYTE> der{0x30, static_cast<BYTE>(content.size())};
    der.insert(der.end(), content.begin(), content.end());
    return der;
}

void device_trust() {
    BCRYPT_ALG_HANDLE ec = nullptr, sha = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    check(BCryptOpenAlgorithmProvider(&ec, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) >= 0,
          "open P-256");
    check(BCryptGenerateKeyPair(ec, &key, 256, 0) >= 0 && BCryptFinalizeKeyPair(key, 0) >= 0,
          "generate P-256");
    DWORD public_size = 0;
    check(BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, nullptr, 0, &public_size, 0) >= 0,
          "public key size");
    std::vector<BYTE> public_blob(public_size);
    check(BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, public_blob.data(), public_size,
                          &public_size, 0) >= 0, "public key export");
    const auto* coordinates = reinterpret_cast<const BCRYPT_ECCKEY_BLOB*>(public_blob.data()) + 1;
    const auto point = reinterpret_cast<const BYTE*>(coordinates);
    const auto public_key = encode_base64(point, 64);
    check(valid_device_key(public_key), "import Android-format public key");

    DeviceChallenge challenge("123456789", "C-987654321", public_key);
    const auto transcript = device_trust_message("123456789", "C-987654321",
                                                  challenge.nonce(), public_key);
    check(BCryptOpenAlgorithmProvider(&sha, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0,
          "open SHA-256");
    DWORD object_size = 0, actual = 0;
    check(BCryptGetProperty(sha, BCRYPT_OBJECT_LENGTH, reinterpret_cast<BYTE*>(&object_size),
                            sizeof(object_size), &actual, 0) >= 0, "hash object size");
    std::vector<BYTE> object(object_size);
    BCRYPT_HASH_HANDLE hash = nullptr;
    check(BCryptCreateHash(sha, &hash, object.data(), object_size, nullptr, 0, 0) >= 0,
          "create SHA-256");
    std::array<BYTE, 32> digest{};
    check(BCryptHashData(hash, reinterpret_cast<BYTE*>(const_cast<char*>(transcript.data())),
                         static_cast<ULONG>(transcript.size()), 0) >= 0 &&
          BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0,
          "hash challenge");
    BCryptDestroyHash(hash);
    std::array<BYTE, 64> raw{};
    DWORD signature_size = 0;
    check(BCryptSignHash(key, nullptr, digest.data(), static_cast<ULONG>(digest.size()),
                         raw.data(), static_cast<ULONG>(raw.size()), &signature_size, 0) >= 0 &&
          signature_size == raw.size(), "sign challenge");
    auto der = der_signature(raw.data());
    auto proof = encode_base64(der.data(), static_cast<DWORD>(der.size()));
    check(challenge.verify(challenge.nonce(), public_key, proof), "verify Android DER signature");
    check(!challenge.verify(challenge.nonce(), public_key, proof), "one-use challenge");

    DeviceChallenge wrong("123456789", "C-987654321", public_key);
    check(!wrong.verify(wrong.nonce(), public_key, "AA=="), "reject malformed proof");
    DeviceChallenge wrong_nonce("123456789", "C-987654321", public_key);
    check(!wrong_nonce.verify(challenge.nonce(), public_key, proof), "reject replayed nonce");
    DeviceChallenge tampered("123456789", "C-987654321", public_key);
    auto tampered_message = device_trust_message("123456789", "C-987654321",
                                                   tampered.nonce(), public_key);
    BCRYPT_HASH_HANDLE tampered_hash = nullptr;
    check(BCryptCreateHash(sha, &tampered_hash, object.data(), object_size, nullptr, 0, 0) >= 0,
          "create tampered challenge hash");
    check(BCryptHashData(tampered_hash, reinterpret_cast<BYTE*>(tampered_message.data()),
            static_cast<ULONG>(tampered_message.size()), 0) >= 0 &&
          BCryptFinishHash(tampered_hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0,
          "hash tampered challenge");
    BCryptDestroyHash(tampered_hash);
    DWORD altered_size = 0;
    check(BCryptSignHash(key, nullptr, digest.data(), static_cast<ULONG>(digest.size()),
            raw.data(), static_cast<ULONG>(raw.size()), &altered_size, 0) >= 0 &&
            altered_size == raw.size(), "sign fresh challenge");
    auto valid_fresh_der = der_signature(raw.data());
    valid_fresh_der.back() ^= 1;
    check(!tampered.verify(tampered.nonce(), public_key,
            encode_base64(valid_fresh_der.data(), static_cast<DWORD>(valid_fresh_der.size()))),
          "reject tampered proof signature");

    auto folder = std::filesystem::temp_directory_path() /
                  ("SailframeTrustTest-" + std::to_string(GetCurrentProcessId()) + "-" +
                   std::to_string(GetTickCount64()));
    std::filesystem::create_directory(folder);
    DeviceTrustStore store(folder, "server.test:9000");
    check(!store.contains("123456789", public_key), "initially untrusted");
    store.remember("123456789", public_key);
    check(store.contains("123456789", public_key), "trusted after explicit remember");
    check(!store.contains("123456788", public_key), "trust bound to host identity");
    check(!DeviceTrustStore(folder, "other.test:9000").contains("123456789", public_key),
          "trust scoped to endpoint");
    DeviceTrustStore reopened(folder, "server.test:9000");
    check(reopened.contains("123456789", public_key), "DPAPI trust persistence");
    {
        auto file = folder / "trusted-devices-server.test_9000.bin";
        std::ifstream input(file, std::ios::binary);
        std::string sealed((std::istreambuf_iterator<char>(input)), {});
        input.close();
        check(!sealed.empty(), "read sealed trust envelope");
        sealed.back() ^= 1;
        std::ofstream output(file, std::ios::binary | std::ios::trunc);
        output.write(sealed.data(), static_cast<std::streamsize>(sealed.size()));
        output.close();
        bool rejected = false;
        try { (void)reopened.contains("123456789", public_key); }
        catch (...) { rejected = true; }
        check(rejected, "tampered trust envelope fails closed");
        // Restore only this synthetic test record so clear can verify revocation.
        store.clear();
        store.remember("123456789", public_key);
    }
    reopened.clear();
    check(!store.contains("123456789", public_key), "clear revokes trust");

    // Verify per-device listing and selective removal.
    BCRYPT_KEY_HANDLE key2 = nullptr;
    check(BCryptGenerateKeyPair(ec, &key2, 256, 0) >= 0 && BCryptFinalizeKeyPair(key2, 0) >= 0,
          "generate second P-256");
    DWORD pub2_size = 0;
    check(BCryptExportKey(key2, nullptr, BCRYPT_ECCPUBLIC_BLOB, nullptr, 0, &pub2_size, 0) >= 0,
          "second public key size");
    std::vector<BYTE> pub2_blob(pub2_size);
    check(BCryptExportKey(key2, nullptr, BCRYPT_ECCPUBLIC_BLOB, pub2_blob.data(), pub2_size,
                          &pub2_size, 0) >= 0, "second public key export");
    const auto* pub2_pt = reinterpret_cast<const BYTE*>(
        reinterpret_cast<const BCRYPT_ECCKEY_BLOB*>(pub2_blob.data()) + 1);
    const auto second_key = encode_base64(pub2_pt, 64);
    BCryptDestroyKey(key2);

    store.remember("123456789", public_key, "C-987654321");
    store.remember("123456789", second_key, "C-111222333");
    auto listed = store.list();
    check(listed.size() == 2 && listed[0].controller == "C-987654321" &&
          !listed[0].added.empty() && device_key_fingerprint(public_key).size() == 14,
          "trust list and metadata");
    check(store.remove({{"123456789", second_key}}) == 1, "selective single removal");
    check(store.contains("123456789", public_key) && !store.contains("123456789", second_key),
          "remaining device stayed trusted after selective remove");
    check(store.remove({{"123456789", public_key}}) == 1 && store.list().empty(),
          "removing last device clears store");

    std::filesystem::remove(folder);

    BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(ec, 0);
    BCryptCloseAlgorithmProvider(sha, 0);
}

void rates() {
    auto info = host_info({0, 0, 2560, 1600}, true).at("host_info");
    check(info.at("supports_capture_fps") && info.at("displays").at(0).at("right") == 2560,
          "display capabilities");
    for (int cap = 1; cap <= 144; ++cap) {
        int rate = cap <= 30 ? 30 : cap <= 60 ? 60 : cap <= 120 ? 120 : 144;
        Packet request{{"type", 11}, {"video_settings", {{"quality", 2}, {"frame_rate", rate},
                        {"capture_fps", cap}, {"preference", 0}, {"request_id", UINT32_MAX}}}};
        auto settings = read_settings(request);
        check(settings && settings->capture_fps == cap && settings->encoder_fps == rate &&
              settings->preference == 0 &&
              settings->reply(true).at("video_settings").at("request_id") == UINT32_MAX,
              "rate negotiation");
        request.at("video_settings").erase("capture_fps");
        request.at("video_settings").erase("preference");
        check(read_settings(request)->capture_fps == rate &&
              read_settings(request)->preference == 1, "legacy client keeps detail preference");
        request["video_settings"]["capture_fps"] = rate + 1;
        check(!read_settings(request), "over-rate");
        request["video_settings"]["capture_fps"] = cap;
        request["video_settings"]["preference"] = 3;
        check(!read_settings(request), "invalid frame preference");
    }
}

void video_settings_contract() {
    using Result = VideoSettings::Result;
    const auto info = host_info({0, 0, 2560, 1600}, true).at("host_info");
    check(info.value("supports_ordered_video_settings", false), "ordered video settings capability");
    Packet packet{{"type", 11}, {"video_settings", {{"quality", 2}, {"frame_rate", 144},
                  {"capture_fps", 144}, {"preference", 0}, {"request_id", UINT32_MAX}}}};
    const auto legacy = read_settings(packet);
    check(legacy && !legacy->ordered, "legacy request does not opt in");
    packet["video_settings"]["ordered"] = 1;
    check(!read_settings(packet), "ordered must be boolean");
    packet["video_settings"]["ordered"] = true;
    const auto parsed = read_settings(packet);
    check(parsed && parsed->ordered, "ordered request parsed");
    const auto reply = parsed->reply(false);
    check(reply.at("type") == 12 && reply.at("video_settings") == Packet{
              {"quality", 2}, {"frame_rate", 144}, {"capture_fps", 144}, {"preference", 0},
              {"request_id", UINT32_MAX}, {"accepted", false}}, "negative reply echoes request");

    const VideoRequest initial{2, 60, 60, 2, 0};
    VideoRequest codec{};
    int limit_quality, capture_fps, fail_codec_quality;
    bool allow_limit, allow_capture;
    auto session = [&](bool limit_set = true) {
        codec = initial;
        limit_quality = limit_set ? initial.quality : -1;
        capture_fps = initial.capture_fps;
        fail_codec_quality = -1;
        allow_limit = allow_capture = true;
        return VideoSettings(initial, limit_set);
    };
    auto expect = [&](VideoSettings& state, VideoRequest request, Result result,
                      const char* expected_calls, const char* reason) {
        std::string calls;
        const auto actual = state.apply(request, [&](const VideoRequest& next) {
            calls += 'E';
            if (next.quality == fail_codec_quality) return false;
            codec = next;
            return true;
        }, [&](int quality) {
            calls += 'L';
            if (!allow_limit) return false;
            limit_quality = quality;
            return true;
        }, [&](int fps) {
            calls += 'C';
            if (!allow_capture) return false;
            capture_fps = fps;
            return true;
        });
        check(actual == result && calls == expected_calls, reason);
    };

    auto ordered = session();
    expect(ordered, *parsed, Result::accepted, "EC", "switch to 144 without resetting quality limit");
    expect(ordered, *parsed, Result::accepted, "", "duplicate success is idempotent");
    expect(ordered, {2, 144, 130, 0, UINT32_MAX, true}, Result::rejected, "", "same ID, different capture");
    expect(ordered, {1, 144, 144, 0, UINT32_MAX, true}, Result::rejected, "", "same ID, different codec");
    expect(ordered, *parsed, Result::accepted, "", "conflict preserves prior result");
    expect(ordered, {2, 144, 132, 0, 1, true}, Result::accepted, "C", "wrap to 1, capture only");
    expect(ordered, *parsed, Result::rejected, "", "pre-wrap request arrived late");
    expect(ordered, *legacy, Result::rejected, "", "cannot bypass ordering once enabled");
    expect(ordered, {2, 144, 132, 0, 2, true}, Result::accepted, "", "unchanged settings");
    check(capture_fps == 132 && codec.encoder_fps == 144 && codec.preference == 0,
          "late request did not change the high-rate configuration");

    auto old_client = session();
    expect(old_client, {2, 60, 50, 2, 9}, Result::accepted, "C", "legacy capture change");
    expect(old_client, {2, 60, 60, 2, 3}, Result::accepted, "C", "legacy IDs need not increase");

    auto changed = session();
    VideoRequest lower{1, 120, 90, 0, 1, true};
    fail_codec_quality = 1;
    expect(changed, lower, Result::rejected, "E", "failed encoder leaves limit and capture alone");
    fail_codec_quality = -1;
    expect(changed, lower, Result::rejected, "", "duplicate encoder failure is not retried");
    ++lower.id;
    allow_limit = false;
    expect(changed, lower, Result::rejected, "ELE", "limit failure restores old encoder");
    check(codec.quality == initial.quality && codec.encoder_fps == initial.encoder_fps &&
          codec.preference == initial.preference && limit_quality == 2 && capture_fps == 60,
          "original configuration retained after rollback");
    allow_limit = true;
    expect(changed, lower, Result::rejected, "", "duplicate limit failure is not retried");
    ++lower.id;
    expect(changed, lower, Result::accepted, "ELC", "new ID can retry after rollback");
    check(codec.quality == 1 && limit_quality == 1 && capture_fps == 90, "retry applied all changes");

    auto missing_limit = session(false);
    expect(missing_limit, {2, 60, 60, 2, 1, true}, Result::accepted, "L", "retry missing initial limit");
    expect(missing_limit, {2, 60, 60, 2, 2, true}, Result::accepted, "", "limit now in place");
    allow_capture = false;
    expect(missing_limit, {2, 60, 50, 2, 3, true}, Result::unavailable, "C", "capture stopped");
    auto rollback_failure = session();
    allow_limit = false;
    fail_codec_quality = initial.quality;
    expect(rollback_failure, lower, Result::unavailable, "ELE", "failed rollback ends session");
}

void device_protocol() {
    Packet legacy{{"type", 3}, {"host_info", {{"platform", "android"}}}};
    check(tablet_hello(legacy) && !tablet_device_key(legacy), "legacy Android hello remains manual-approval path");
    Packet malformed{{"type", 3}, {"host_info", {{"platform", "android"},
            {"device_trust", {{"version", 1}, {"public_key", "bad"}}}}}};
    check(tablet_hello(malformed) && tablet_device_key(malformed) &&
          tablet_device_key(malformed)->empty(), "malformed advertised key fails closed");
    Packet challenge = device_challenge("123456789", "C-987654321", "nonce", "key");
    check(challenge.at("type") == "device_trust_challenge" && challenge.at("version") == 1 &&
          challenge.at("controller_id") == "C-987654321", "challenge wire contract");
    Packet proof{{"type", "device_trust_proof"}, {"version", 1}, {"nonce", std::string(44, 'A')},
                 {"public_key", std::string(88, 'A')}, {"signature", std::string(96, 'A')}};
    check(read_device_proof(proof).has_value(), "proof parsed");
    proof["version"] = 2;
    check(!read_device_proof(proof), "reject unsupported proof version");
}

void consent() {
    Room room(L"test");
    MiniRtcParams p{};
    room.bind(p);
    Event e{};
    auto take = [&] { return room.next(e, Clock::now()); };
    auto press = [&](const char* id) {
        p.on_receive_data_buffer("{}", 2, id, 11, "keyboard", 8, p.user_data);
    };
    constexpr char guest[] = "C-000000001";
    p.on_connection_status(MiniRtcConnectionConnected, guest, 11, p.user_data);
    check(take() && e.kind == Event::link, "link");
    View state;
    state.phase = Phase::request;
    room.publish(state);
    room.accept();
    check(!take(), "plaintext acceptance");
    MiniRtcNetTrafficStats stats{};
    stats.srtp_active = true;
    p.on_net_status_report(nullptr, 0, MiniRtcTraversalP2P, &stats, guest, 11, p.user_data);
    check(take() && e.kind == Event::path, "secure transport");
    press(guest);
    room.accept();
    check(take() && e.kind == Event::allow && !take(), "pre-consent input replay");
    state.phase = Phase::active;
    room.publish(state);
    press("C-000000002");
    check(!take(), "wrong controller");
    press(guest);
    check(take() && e.kind == Event::packet, "active input");
    press(guest);
    stats.srtp_active = false;
    p.on_net_status_report(nullptr, 0, MiniRtcTraversalP2P, &stats, guest, 11, p.user_data);
    check(room.stopped() && !take(), "encryption lost");
}

void reconnect_policy() {
    using namespace std::chrono_literals;
    ReconnectPolicy policy;
    check(policy.enabled() && policy.attempts() == 0 && !policy.waiting(), "initial armed state");

    auto now = Clock::time_point{};
    constexpr std::array<int, 6> expected_delays{2, 4, 8, 15, 30, 30};
    for (size_t i = 0; i < expected_delays.size(); ++i) {
        const int attempt = static_cast<int>(i + 1);
        const int delay = expected_delays[i];
        check(!policy.poll_retry(now), "first error schedules backoff instead of immediate retry");
        check(policy.waiting() && policy.attempts() == attempt, "scheduled attempt count");
        check(policy.seconds_remaining(now) == delay, "full backoff delay initially");
        check(policy.seconds_remaining(now + 1ms) == delay, "ceil seconds remaining");
        check(!policy.poll_retry(now + std::chrono::seconds(delay) - 1ms), "not due before deadline");
        now += std::chrono::seconds(delay);
        check(policy.poll_retry(now), "fires at exact deadline");
        check(!policy.waiting() && policy.seconds_remaining(now) == 0, "clears waiting after firing");
    }

    policy.on_online();
    check(policy.enabled() && policy.attempts() == 0 && !policy.waiting(), "online resets backoff");
    check(!policy.poll_retry(now), "post-online error starts from attempt 1");
    check(policy.attempts() == 1 && policy.seconds_remaining(now) == 2, "post-online backoff resets to 2s");

    policy.cancel();
    check(!policy.enabled() && !policy.waiting() && policy.attempts() == 0, "cancel disarms immediately");
    check(!policy.poll_retry(now + 1000s), "cancelled policy never retries");

    policy.arm();
    check(policy.enabled() && policy.attempts() == 0, "arm re-enables policy");
    check(!policy.poll_retry(now), "re-armed error schedules attempt 1");
    check(policy.attempts() == 1 && policy.seconds_remaining(now) == 2, "re-armed backoff starts at 2s");

    policy.on_lock(false); // Was backing off, not an idle manual stop.
    policy.on_lock(false);
    policy.arm();
    check(policy.locked() && !policy.enabled() && !policy.poll_retry(now + 20s) &&
          !policy.resume_if_closed(true), "restarted while locked");
    policy.on_unlock();
    check(policy.resume_if_closed(true) && policy.enabled() && !policy.resume_if_closed(true),
          "closed before unlock must resume just once");
    policy.on_lock(true);
    policy.on_unlock();
    check(!policy.resume_if_closed(false) && policy.resume_if_closed(true),
          "early unlock lost restart or raced worker shutdown");
    policy.on_lock(true);
    policy.cancel();
    policy.on_unlock();
    check(!policy.resume_if_closed(true) && !policy.enabled(), "manual stop lost during lock");
    policy.on_lock(true); // Stale UI may still say active.
    policy.on_unlock();
    check(!policy.resume_if_closed(true), "stale active state rearmed a stopped host");
    policy.arm();
    policy.on_lock(false);
    policy.on_unlock();
    check(!policy.resume_if_closed(true), "pending approval resumed automatically");

    check(format_retry_message(L"服务器登录失败。", 3, 2) == L"服务器登录失败。\n3 秒后自动重连（第 2 次）",
          "format retry message with reason");
    check(format_retry_message(L"", 0, 0) == L"1 秒后自动重连（第 1 次）",
          "format retry message clamps bounds");
}

void route_classification() {
    check(classify_direct_route("", "") == DirectRouteTier::Generic, "empty endpoint defaults to generic");
    check(classify_direct_route("192.168.1.5:5000", "192.168.1.20:6000") == DirectRouteTier::Lan,
          "rfc1918 class C classifies as LAN");
    check(classify_direct_route("10.0.0.2:1234", "172.16.8.9:4321") == DirectRouteTier::Lan,
          "rfc1918 class A/B classifies as LAN");
    check(classify_direct_route("192.168.1.5:5000", "203.0.113.10:3478") == DirectRouteTier::WanP2p,
          "public IPv4 classifies as WAN P2P");
    check(classify_direct_route("192.168.1.5:5000", "198.18.0.2:3478") == DirectRouteTier::WanP2p,
          "fake-ip TUN range never classified as LAN");
    check(classify_direct_route("192.168.1.5:5000", "100.64.0.10:3478") == DirectRouteTier::WanP2p,
          "CGNAT overlay never classified as LAN");
    check(classify_direct_route("[2409:8a20:100:1::2]:5000", "[2409:8a20:100:1::9]:6000") == DirectRouteTier::Lan,
          "same /64 global IPv6 classifies as LAN");
    check(classify_direct_route("[2409:8a20:100:1::2]:5000", "[240e:390:200:2::9]:6000") == DirectRouteTier::WanP2p,
          "different /64 global IPv6 classifies as WAN P2P");
    check(classify_direct_route("[fd00::1]:5000", "[fd00::2]:6000") == DirectRouteTier::Lan,
          "LAN ULA IPv6 classifies as LAN");
    check(classify_direct_route("[fd7a:115c:a1e0::1]:5000", "[fd7a:115c:a1e0::2]:6000") == DirectRouteTier::WanP2p,
          "Tailscale ULA classifies as WAN P2P");
}

void privacy_screen_contract() {
    const auto advertised = host_info({0, 0, 1920, 1080}, true);
    check(advertised.at("host_info").value("supports_privacy_screen", false),
          "host_info advertises privacy screen support");

    check(read_privacy_screen(Packet{{"type", "privacy_screen"}, {"enabled", true}}) == std::optional<bool>(true),
          "read_privacy_screen parses enable");
    check(read_privacy_screen(Packet{{"type", "privacy_screen"}, {"enabled", false}}) == std::optional<bool>(false),
          "read_privacy_screen parses disable");
    check(!read_privacy_screen(Packet{{"type", "other"}, {"enabled", true}}).has_value(),
          "read_privacy_screen rejects mismatched type");
    check(!read_privacy_screen(Packet{{"type", "privacy_screen"}, {"enabled", "true"}}).has_value(),
          "read_privacy_screen rejects non-boolean enabled");
    check(!read_privacy_screen(Packet{{"type", "privacy_screen"}}).has_value(),
          "read_privacy_screen rejects missing enabled");

    const auto enabled_reply = privacy_screen_state(true, true);
    check(enabled_reply.at("type") == "privacy_screen_state" &&
              enabled_reply.at("enabled") == true &&
              enabled_reply.at("accepted") == true,
          "privacy_screen_state serializes enabled state");
    const auto rejected_reply = privacy_screen_state(false, false);
    check(rejected_reply.at("type") == "privacy_screen_state" &&
              rejected_reply.at("enabled") == false &&
              rejected_reply.at("accepted") == false,
          "privacy_screen_state serializes rejected state");

    PrivacyScreen curtain;
    check(!curtain.active(), "privacy screen starts inactive");
    check(curtain.set_enabled(true) && curtain.active(),
          "privacy screen enables with WDA_EXCLUDEFROMCAPTURE");
    check(curtain.set_enabled(false) && !curtain.active(),
          "privacy screen disables cleanly");
}

void audio_and_network_contract() {
    const auto advertised = host_info({0, 0, 1920, 1080}, true).at("host_info");
    check(advertised.value("supports_audio", false) && advertised.value("supports_host_mute", false),
          "host_info advertises audio and host mute");

    auto parsed = read_audio_control(Packet{
        {"type", "audio_control"}, {"audio_enabled", true}, {"host_muted", true}
    });
    check(parsed && parsed->audio_enabled && parsed->host_muted,
          "read_audio_control parses enabled + muted");
    check(!read_audio_control(Packet{{"type", "audio_control"}, {"audio_enabled", true}}).has_value(),
          "read_audio_control rejects missing host_muted");
    check(!read_audio_control(Packet{{"type", "other"}, {"audio_enabled", true}, {"host_muted", false}}).has_value(),
          "read_audio_control rejects wrong type");

    const auto reply = audio_state(true, true, true);
    check(reply.at("type") == "audio_state" &&
          reply.at("audio_enabled") == true &&
          reply.at("host_muted") == true &&
          reply.at("accepted") == true,
          "audio_state serializes reply");

    check(bitrate_limit_for_quality(0) == 10'000'000 &&
          bitrate_limit_for_quality(1) == 16'000'000 &&
          bitrate_limit_for_quality(2) == 25'000'000,
          "bitrate limits map cleanly per quality tier");
}

void power_and_wol_contract() {
    const uint8_t sample_mac[6] = {0xAA, 0xBB, 0xCC, 0x01, 0x02, 0xFF};
    check(format_mac(sample_mac) == "AA:BB:CC:01:02:FF", "format_mac uppercase colon format");
    check(parse_power_action("lock") == PowerAction::lock &&
          parse_power_action("restart") == PowerAction::restart &&
          parse_power_action("shutdown") == PowerAction::shutdown &&
          !parse_power_action("hibernate").has_value(),
          "parse_power_action validates actions");
    check(read_power_control(Packet{{"type", "power_control"}, {"action", "lock"}}) == PowerAction::lock &&
          read_power_control(Packet{{"type", "power_control"}, {"action", "restart"}}) == PowerAction::restart &&
          !read_power_control(Packet{{"type", "power_control"}, {"action", "bogus"}}).has_value() &&
          !read_power_control(Packet{{"type", "other"}, {"action", "lock"}}).has_value(),
          "read_power_control parses and rejects invalid requests");
    const auto reply = power_state(PowerAction::shutdown, true);
    check(reply.at("type") == "power_state" &&
          reply.at("action") == "shutdown" &&
          reply.at("accepted") == true,
          "power_state serializes reply");
    const auto info = host_info({0, 0, 1920, 1080}, true, {"AA:BB:CC:01:02:FF"});
    const auto& body = info.at("host_info");
    check(body.at("supports_power_control") == true &&
          body.at("wol_macs").is_array() &&
          body.at("wol_macs").size() == 1 &&
          body.at("wol_macs")[0] == "AA:BB:CC:01:02:FF",
          "host_info advertises power control and WOL MACs");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "device_trust") {
            device_protocol();
            device_trust();
            std::cout << "PASS: device trust protocol, proof, replay, DPAPI persistence and revoke.\n";
            return 0;
        }
        rates();
        video_settings_contract();
        identity();
        consent();
        reconnect_policy();
        route_classification();
        privacy_screen_contract();
        audio_and_network_contract();
        power_and_wol_contract();
        const ServerProfile sys_profile = make_server_profile(
            "test-sys", L"Test", "signal.example.com", 9090, "", false);
        check(configure_trust(sys_profile) && has_trusted_root(sys_profile),
              "system CA profile should be accepted");
        for (const auto& profile : builtin_server_profiles())
            check(configure_trust(profile), "invalid server CA policy");
        ServerProfile malformed_pin = sys_profile;
        malformed_pin.root_pin = "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!";
        check(!configure_trust(malformed_pin) && !has_trusted_root(malformed_pin),
              "malformed server CA pin must be rejected");
        if constexpr (has_builtin_servers) {
            check(configure_trust(), "invalid default CA policy");
        }
        std::cout << "PASS: rates, DPAPI, authorization, disconnect. Profile CA: "
                  << (has_builtin_servers ? (has_trusted_root() ? "ready" : "missing") : "system") << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
