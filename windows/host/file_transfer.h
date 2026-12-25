#pragma once
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace sailframe {

inline constexpr uint32_t kFileChunkSize = 32768;
inline constexpr uint64_t kFileAckEveryBytes = 4ULL * kFileChunkSize;
inline constexpr uint64_t kMaxFileSize = 4ULL * 1024 * 1024 * 1024;
inline constexpr size_t kFileHeaderSize = 24;

struct FileChunkHeader {
    uint32_t id = 0;
    uint64_t offset = 0;
    uint32_t length = 0;
    uint32_t flags = 0;
};

// Pure helpers exposed for unit testing.
std::wstring sanitize_filename(std::string_view utf8_name);
std::filesystem::path unique_target_path(const std::filesystem::path& dir,
                                         const std::wstring& filename);
std::string encode_file_chunk(const FileChunkHeader& header, const char* data, size_t len);
bool decode_file_chunk(std::string_view frame, FileChunkHeader& header, std::string_view& payload);
std::filesystem::path default_downloads_dir();

// Bidirectional file transfer engine over MiniRTC reliable "file" & "file_feedback" streams.
// Owned and driven by a single session worker thread. Host allocates odd transfer IDs.
class FileTransfer final {
public:
    // Return 0 on success, -1 if backpressured (retry later), or < -1 on fatal error.
    using SendFn = std::function<int(const char* stream, std::string_view data)>;
    using NoticeFn = std::function<void(const std::wstring& title, const std::wstring& body)>;

    FileTransfer(std::filesystem::path download_dir, SendFn send, NoticeFn notify = {});
    ~FileTransfer();

    FileTransfer(const FileTransfer&) = delete;
    FileTransfer& operator=(const FileTransfer&) = delete;

    void enqueue_send(const std::filesystem::path& path);
    void on_data(std::string_view bytes);
    void on_feedback(std::string_view json_text);
    void pump_send();
    bool has_active_send() const;
    void set_media_pressure(bool video_active, int rtt_ms) noexcept;
    uint64_t active_window_bytes() const noexcept;
    void cancel_all();

private:
    struct Outgoing;
    struct Incoming;

    void send_feedback(const std::string& json_text);
    void start_next_outgoing();
    void finish_outgoing(uint32_t id, bool ok, const std::wstring& detail);
    void abort_incoming(uint32_t id, const std::string& reason, bool notify_peer);

    std::filesystem::path download_dir_;
    SendFn send_;
    NoticeFn notify_;
    uint32_t next_id_ = 1; // Odd IDs on Windows host; Android uses even IDs.
    std::deque<std::filesystem::path> pending_paths_;
    std::unique_ptr<Outgoing> outgoing_;
    std::map<uint32_t, std::unique_ptr<Incoming>> incoming_;
    bool media_busy_ = false;
    std::chrono::steady_clock::time_point last_send_time_{};
};

} // namespace sailframe
