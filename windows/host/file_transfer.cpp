#include "file_transfer.h"
#include "streams.h"
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cstring>
#include <cwctype>
#include <fstream>

namespace sailframe {
namespace {
using Json = nlohmann::json;

constexpr char kMagic[4] = {'S', 'F', '0', '1'};
constexpr uint64_t kBusyWindowBytes = 2ULL * kFileChunkSize;
constexpr uint64_t kIdleWindowBytes = 16ULL * kFileChunkSize;
constexpr int kBusyChunksPerPump = 1;
constexpr int kIdleChunksPerPump = 6;
constexpr auto kBusyMinInterval = std::chrono::milliseconds(6);

void write_u32_le(char* dst, uint32_t v) {
    dst[0] = static_cast<char>(v & 0xffu);
    dst[1] = static_cast<char>((v >> 8) & 0xffu);
    dst[2] = static_cast<char>((v >> 16) & 0xffu);
    dst[3] = static_cast<char>((v >> 24) & 0xffu);
}

void write_u64_le(char* dst, uint64_t v) {
    for (int i = 0; i < 8; ++i) dst[i] = static_cast<char>((v >> (i * 8)) & 0xffu);
}

uint32_t read_u32_le(const char* src) {
    return static_cast<uint32_t>(static_cast<uint8_t>(src[0])) |
           (static_cast<uint32_t>(static_cast<uint8_t>(src[1])) << 8) |
           (static_cast<uint32_t>(static_cast<uint8_t>(src[2])) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(src[3])) << 24);
}

uint64_t read_u64_le(const char* src) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= static_cast<uint64_t>(static_cast<uint8_t>(src[i])) << (i * 8);
    }
    return v;
}

std::string to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                      nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                        out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring from_utf8(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                      nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        out.data(), n);
    return out;
}

bool is_reserved_windows_name(const std::wstring& stem) {
    std::wstring upper;
    upper.reserve(stem.size());
    for (wchar_t ch : stem) upper.push_back(static_cast<wchar_t>(std::towupper(ch)));
    static const wchar_t* const reserved[] = {
        L"CON", L"PRN", L"AUX", L"NUL",
        L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9",
        L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"
    };
    for (const wchar_t* name : reserved) {
        if (upper == name) return true;
    }
    return false;
}

std::string hex_encode(const uint8_t* bytes, size_t len) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(digits[(bytes[i] >> 4) & 0x0f]);
        out.push_back(digits[bytes[i] & 0x0f]);
    }
    return out;
}

bool equal_hex_ci(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
}

class Sha256 {
public:
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return;
        DWORD obj_len = 0, got = 0;
        if (BCryptGetProperty(alg_, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len),
                              sizeof(obj_len), &got, 0) < 0) return;
        obj_.resize(obj_len);
        ok_ = BCryptCreateHash(alg_, &hash_, obj_.data(), obj_len, nullptr, 0, 0) >= 0;
    }
    ~Sha256() {
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;

    bool ok() const { return ok_; }

    bool update(const void* data, size_t len) {
        if (!ok_) return false;
        if (len == 0) return true;
        return BCryptHashData(hash_, const_cast<PUCHAR>(static_cast<const UCHAR*>(data)),
                              static_cast<ULONG>(len), 0) >= 0;
    }

    std::string finish() {
        if (!ok_) return {};
        std::array<uint8_t, 32> digest{};
        ok_ = false;
        if (BCryptFinishHash(hash_, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) {
            return {};
        }
        return hex_encode(digest.data(), digest.size());
    }

private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
    std::vector<UCHAR> obj_;
    bool ok_ = false;
};

Json parse_json(std::string_view text) {
    auto limit = [](int depth, Json::parse_event_t, Json&) { return depth <= 4; };
    try {
        return Json::parse(text, limit, false);
    } catch (...) {
        return {};
    }
}
} // namespace

std::wstring sanitize_filename(std::string_view utf8_name) {
    std::wstring raw = from_utf8(utf8_name);
    // Keep only the basename after any slash/backslash.
    const size_t cut = raw.find_last_of(L"/\\");
    if (cut != std::wstring::npos) raw = raw.substr(cut + 1);

    std::wstring clean;
    clean.reserve(raw.size());
    for (wchar_t ch : raw) {
        if (ch < 0x20 || ch == 0x7f ||
            ch == L'<' || ch == L'>' || ch == L':' || ch == L'"' ||
            ch == L'/' || ch == L'\\' || ch == L'|' || ch == L'?' || ch == L'*') {
            clean.push_back(L'_');
        } else {
            clean.push_back(ch);
        }
    }
    while (!clean.empty() && (clean.front() == L' ' || clean.front() == L'.')) clean.erase(clean.begin());
    while (!clean.empty() && (clean.back() == L' ' || clean.back() == L'.')) clean.pop_back();
    if (clean.empty()) return L"file.bin";

    if (clean.size() > 180) {
        const size_t dot = clean.find_last_of(L'.');
        if (dot != std::wstring::npos && clean.size() - dot <= 16) {
            const std::wstring ext = clean.substr(dot);
            clean = clean.substr(0, 180 - ext.size()) + ext;
        } else {
            clean.resize(180);
        }
    }

    const size_t dot = clean.find(L'.');
    const std::wstring stem = dot == std::wstring::npos ? clean : clean.substr(0, dot);
    if (is_reserved_windows_name(stem)) {
        clean.insert(clean.begin(), L'_');
    }
    return clean;
}

std::filesystem::path unique_target_path(const std::filesystem::path& dir,
                                         const std::wstring& filename) {
    std::filesystem::path candidate = dir / filename;
    std::error_code ec;
    if (!std::filesystem::exists(candidate, ec)) return candidate;

    const std::filesystem::path name_path(filename);
    const std::wstring stem = name_path.stem().wstring();
    const std::wstring ext = name_path.extension().wstring();
    for (int i = 1; i < 10000; ++i) {
        candidate = dir / (stem + L" (" + std::to_wstring(i) + L")" + ext);
        if (!std::filesystem::exists(candidate, ec)) return candidate;
    }
    return dir / (stem + L"_" + std::to_wstring(GetTickCount64()) + ext);
}

std::string encode_file_chunk(const FileChunkHeader& header, const char* data, size_t len) {
    std::string out;
    out.resize(kFileHeaderSize + len);
    std::memcpy(out.data(), kMagic, 4);
    write_u32_le(out.data() + 4, header.id);
    write_u64_le(out.data() + 8, header.offset);
    write_u32_le(out.data() + 16, static_cast<uint32_t>(len));
    write_u32_le(out.data() + 20, header.flags);
    if (len > 0 && data) {
        std::memcpy(out.data() + kFileHeaderSize, data, len);
    }
    return out;
}

bool decode_file_chunk(std::string_view frame, FileChunkHeader& header, std::string_view& payload) {
    if (frame.size() < kFileHeaderSize) return false;
    if (std::memcmp(frame.data(), kMagic, 4) != 0) return false;
    const uint32_t len = read_u32_le(frame.data() + 16);
    if (len > kFileChunkSize || frame.size() != kFileHeaderSize + len) return false;
    header.id = read_u32_le(frame.data() + 4);
    header.offset = read_u64_le(frame.data() + 8);
    header.length = len;
    header.flags = read_u32_le(frame.data() + 20);
    payload = frame.substr(kFileHeaderSize, len);
    return header.id != 0;
}

std::filesystem::path default_downloads_dir() {
    PWSTR raw = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_CREATE, nullptr, &raw)) && raw) {
        std::filesystem::path base(raw);
        CoTaskMemFree(raw);
        return base / L"Sailframe";
    }
    wchar_t profile[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return std::filesystem::path(profile) / L"Downloads" / L"Sailframe";
    }
    return std::filesystem::temp_directory_path() / L"Sailframe";
}

struct FileTransfer::Outgoing {
    uint32_t id = 0;
    std::wstring name;
    uint64_t size = 0;
    uint64_t sent_offset = 0;
    uint64_t ack_offset = 0;
    bool accepted = false;
    bool complete_sent = false;
    std::ifstream file;
    Sha256 hash;
    std::string staged_frame;
    uint32_t staged_bytes = 0;
};

struct FileTransfer::Incoming {
    uint32_t id = 0;
    std::wstring name;
    uint64_t size = 0;
    uint64_t received = 0;
    uint64_t last_acked = 0;
    std::filesystem::path part_path;
    std::ofstream file;
    Sha256 hash;

    ~Incoming() { cleanup(); }
    void cleanup() {
        if (file.is_open()) file.close();
        if (!part_path.empty()) {
            std::error_code ec;
            std::filesystem::remove(part_path, ec);
            part_path.clear();
        }
    }
};

FileTransfer::FileTransfer(std::filesystem::path download_dir, SendFn send, NoticeFn notify)
    : download_dir_(download_dir.empty() ? default_downloads_dir() : std::move(download_dir)),
      send_(std::move(send)),
      notify_(std::move(notify)) {}

FileTransfer::~FileTransfer() {
    cancel_all();
}

void FileTransfer::send_feedback(const std::string& json_text) {
    if (send_) send_(file_feedback_stream, json_text);
}

bool FileTransfer::has_active_send() const {
    return outgoing_ != nullptr && outgoing_->accepted &&
           (!outgoing_->complete_sent || !outgoing_->staged_frame.empty());
}

void FileTransfer::set_media_pressure(bool video_active, int rtt_ms) noexcept {
    media_busy_ = video_active || rtt_ms >= 50;
}

uint64_t FileTransfer::active_window_bytes() const noexcept {
    return media_busy_ ? kBusyWindowBytes : kIdleWindowBytes;
}

void FileTransfer::enqueue_send(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return;
    pending_paths_.push_back(path);
    if (!outgoing_) start_next_outgoing();
}

void FileTransfer::start_next_outgoing() {
    while (!outgoing_ && !pending_paths_.empty()) {
        std::filesystem::path path = std::move(pending_paths_.front());
        pending_paths_.pop_front();
        std::error_code ec;
        const uint64_t size = std::filesystem::file_size(path, ec);
        if (ec || size > kMaxFileSize) {
            if (notify_) notify_(L"无法发送文件", path.filename().wstring() + L" 超出大小限制或无法读取");
            continue;
        }
        auto out = std::make_unique<Outgoing>();
        out->file.open(path, std::ios::binary);
        if (!out->file.is_open() || !out->hash.ok()) {
            if (notify_) notify_(L"无法发送文件", L"未能打开 " + path.filename().wstring());
            continue;
        }
        out->id = next_id_;
        next_id_ += 2;
        out->name = sanitize_filename(to_utf8(path.filename().wstring()));
        out->size = size;
        Json offer{{"type", "file_offer"},
                   {"id", out->id},
                   {"name", to_utf8(out->name)},
                   {"size", out->size},
                   {"chunk", kFileChunkSize}};
        send_feedback(offer.dump());
        outgoing_ = std::move(out);
    }
}

void FileTransfer::finish_outgoing(uint32_t id, bool ok, const std::wstring& detail) {
    if (!outgoing_ || outgoing_->id != id) return;
    const std::wstring name = outgoing_->name;
    outgoing_.reset();
    if (notify_) {
        if (ok) notify_(L"文件已发送", name);
        else notify_(L"文件发送失败", detail.empty() ? name : (name + L" · " + detail));
    }
    start_next_outgoing();
}

void FileTransfer::pump_send() {
    if (!outgoing_ || !outgoing_->accepted || outgoing_->complete_sent || !send_) return;

    const auto now = std::chrono::steady_clock::now();
    const bool ready_to_complete = outgoing_->staged_frame.empty() &&
                                   outgoing_->sent_offset >= outgoing_->size;
    if (media_busy_ && !ready_to_complete &&
        last_send_time_.time_since_epoch().count() != 0 &&
        now - last_send_time_ < kBusyMinInterval) {
        return;
    }

    const int max_chunks = media_busy_ ? kBusyChunksPerPump : kIdleChunksPerPump;
    const uint64_t window_bytes = active_window_bytes();
    int sent_this_tick = 0;
    std::array<char, kFileChunkSize> buf{};
    while (sent_this_tick < max_chunks) {
        if (!outgoing_->staged_frame.empty()) {
            const int rc = send_(file_stream, outgoing_->staged_frame);
            if (rc == -1) return; // Backpressured; retry next tick.
            if (rc < -1) {
                finish_outgoing(outgoing_->id, false, L"通道中断");
                return;
            }
            last_send_time_ = std::chrono::steady_clock::now();
            outgoing_->sent_offset += outgoing_->staged_bytes;
            outgoing_->staged_frame.clear();
            outgoing_->staged_bytes = 0;
            ++sent_this_tick;
            continue;
        }

        if (outgoing_->sent_offset >= outgoing_->size) {
            const std::string digest = outgoing_->hash.finish();
            Json done{{"type", "file_complete"}, {"id", outgoing_->id}, {"sha256", digest}};
            send_feedback(done.dump());
            outgoing_->complete_sent = true;
            return;
        }

        if (outgoing_->sent_offset - outgoing_->ack_offset >= window_bytes) return;

        const uint64_t remain = outgoing_->size - outgoing_->sent_offset;
        const size_t want = static_cast<size_t>(std::min<uint64_t>(remain, kFileChunkSize));
        outgoing_->file.read(buf.data(), static_cast<std::streamsize>(want));
        const auto got = static_cast<size_t>(outgoing_->file.gcount());
        if (got == 0) {
            send_feedback(Json{{"type", "file_cancel"}, {"id", outgoing_->id},
                               {"reason", "read_error"}}.dump());
            finish_outgoing(outgoing_->id, false, L"读取文件失败");
            return;
        }
        if (!outgoing_->hash.update(buf.data(), got)) {
            send_feedback(Json{{"type", "file_cancel"}, {"id", outgoing_->id},
                               {"reason", "hash_error"}}.dump());
            finish_outgoing(outgoing_->id, false, L"校验计算失败");
            return;
        }
        FileChunkHeader hdr{outgoing_->id, outgoing_->sent_offset, static_cast<uint32_t>(got), 0};
        outgoing_->staged_frame = encode_file_chunk(hdr, buf.data(), got);
        outgoing_->staged_bytes = static_cast<uint32_t>(got);
    }
}

void FileTransfer::abort_incoming(uint32_t id, const std::string& reason, bool notify_peer) {
    auto it = incoming_.find(id);
    if (it != incoming_.end()) {
        it->second->cleanup();
        incoming_.erase(it);
    }
    if (notify_peer) {
        send_feedback(Json{{"type", "file_cancel"}, {"id", id}, {"reason", reason}}.dump());
    }
}

void FileTransfer::on_data(std::string_view bytes) {
    FileChunkHeader hdr{};
    std::string_view payload;
    if (!decode_file_chunk(bytes, hdr, payload)) return;
    auto it = incoming_.find(hdr.id);
    if (it == incoming_.end()) return;
    Incoming& in = *it->second;
    if (hdr.offset != in.received || in.received + payload.size() > in.size) {
        abort_incoming(hdr.id, "offset_mismatch", true);
        return;
    }
    if (!payload.empty()) {
        in.file.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        if (!in.file || !in.hash.update(payload.data(), payload.size())) {
            abort_incoming(hdr.id, "write_error", true);
            return;
        }
        in.received += payload.size();
    }
    if (in.received - in.last_acked >= kFileAckEveryBytes || in.received == in.size) {
        in.last_acked = in.received;
        send_feedback(Json{{"type", "file_ack"}, {"id", in.id}, {"offset", in.received}}.dump());
    }
}

void FileTransfer::on_feedback(std::string_view json_text) {
    Json msg = parse_json(json_text);
    if (!msg.is_object() || !msg.contains("type") || !msg["type"].is_string()) return;
    const std::string type = msg["type"].get<std::string>();
    const uint32_t id = (msg.contains("id") && msg["id"].is_number_unsigned())
                            ? msg["id"].get<uint32_t>() : 0;
    if (id == 0) return;

    if (type == "file_offer") {
        if (!msg.contains("name") || !msg["name"].is_string() ||
            !msg.contains("size") || !msg["size"].is_number_unsigned()) {
            return;
        }
        const uint64_t size = msg["size"].get<uint64_t>();
        if (size > kMaxFileSize || incoming_.size() >= 8) {
            send_feedback(Json{{"type", "file_cancel"}, {"id", id}, {"reason", "rejected"}}.dump());
            return;
        }
        std::error_code ec;
        std::filesystem::create_directories(download_dir_, ec);
        if (ec) {
            send_feedback(Json{{"type", "file_cancel"}, {"id", id}, {"reason", "dir_error"}}.dump());
            return;
        }
        auto in = std::make_unique<Incoming>();
        in->id = id;
        in->name = sanitize_filename(msg["name"].get<std::string>());
        in->size = size;
        in->part_path = download_dir_ / (in->name + L"." + std::to_wstring(id) + L".part");
        in->file.open(in->part_path, std::ios::binary | std::ios::trunc);
        if (!in->file.is_open() || !in->hash.ok()) {
            send_feedback(Json{{"type", "file_cancel"}, {"id", id}, {"reason", "open_error"}}.dump());
            return;
        }
        incoming_[id] = std::move(in);
        send_feedback(Json{{"type", "file_accept"}, {"id", id}}.dump());
        return;
    }

    if (type == "file_complete") {
        auto it = incoming_.find(id);
        if (it == incoming_.end()) return;
        std::unique_ptr<Incoming> in = std::move(it->second);
        incoming_.erase(it);
        const std::string expected = (msg.contains("sha256") && msg["sha256"].is_string())
                                         ? msg["sha256"].get<std::string>() : std::string{};
        in->file.close();
        const std::string actual = in->hash.finish();
        if (in->received != in->size || actual.empty() ||
            (!expected.empty() && !equal_hex_ci(actual, expected))) {
            in->cleanup();
            send_feedback(Json{{"type", "file_done"}, {"id", id}, {"ok", false},
                               {"saved_name", ""}, {"error", "checksum_mismatch"}}.dump());
            return;
        }
        const std::filesystem::path target = unique_target_path(download_dir_, in->name);
        if (!MoveFileExW(in->part_path.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            in->cleanup();
            send_feedback(Json{{"type", "file_done"}, {"id", id}, {"ok", false},
                               {"saved_name", ""}, {"error", "rename_failed"}}.dump());
            return;
        }
        in->part_path.clear();
        const std::wstring saved_name = target.filename().wstring();
        send_feedback(Json{{"type", "file_done"}, {"id", id}, {"ok", true},
                           {"saved_name", to_utf8(saved_name)}, {"error", ""}}.dump());
        if (notify_) {
            notify_(L"已收到文件", saved_name + L" · 已保存至下载/Sailframe");
        }
        return;
    }

    if (type == "file_accept") {
        if (outgoing_ && outgoing_->id == id) {
            outgoing_->accepted = true;
            pump_send();
        }
        return;
    }

    if (type == "file_ack") {
        if (outgoing_ && outgoing_->id == id &&
            msg.contains("offset") && msg["offset"].is_number_unsigned()) {
            const uint64_t off = msg["offset"].get<uint64_t>();
            if (off > outgoing_->ack_offset && off <= outgoing_->sent_offset) {
                outgoing_->ack_offset = off;
            }
        }
        return;
    }

    if (type == "file_done") {
        if (outgoing_ && outgoing_->id == id) {
            const bool ok = msg.contains("ok") && msg["ok"].is_boolean() && msg["ok"].get<bool>();
            const std::wstring err = (msg.contains("error") && msg["error"].is_string())
                                         ? from_utf8(msg["error"].get<std::string>()) : L"";
            finish_outgoing(id, ok, err);
        }
        return;
    }

    if (type == "file_cancel") {
        abort_incoming(id, "cancelled", false);
        if (outgoing_ && outgoing_->id == id) {
            finish_outgoing(id, false, L"对方已取消");
        }
    }
}

void FileTransfer::cancel_all() {
    pending_paths_.clear();
    outgoing_.reset();
    incoming_.clear();
}

} // namespace sailframe
