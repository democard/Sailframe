#include "host/file_transfer.h"
#include "host/streams.h"
#include <windows.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

std::vector<char> read_all(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    check(in.is_open(), "open file");
    return std::vector<char>((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
}
} // namespace

int main() {
    using namespace sailframe;
    namespace fs = std::filesystem;

    // 1. Filename sanitization.
    check(sanitize_filename("../../evil/..\\CON.txt") == L"_CON.txt", "traversal + reserved");
    check(sanitize_filename("a<b>c:d\"e|f?g*h.pdf") == L"a_b_c_d_e_f_g_h.pdf", "illegal chars");
    check(sanitize_filename("...  ") == L"file.bin", "blank fallback");
    check(sanitize_filename("中文测试.png") == L"中文测试.png", "unicode preserved");

    // 2. Binary chunk round-trip.
    const std::string payload = "hello sailframe file chunk";
    const std::string frame = encode_file_chunk({7, 65536, static_cast<uint32_t>(payload.size()), 0},
                                                payload.data(), payload.size());
    FileChunkHeader parsed{};
    std::string_view out_payload;
    check(decode_file_chunk(frame, parsed, out_payload), "decode chunk");
    check(parsed.id == 7 && parsed.offset == 65536 && parsed.length == payload.size(), "header match");
    check(out_payload == payload, "payload match");
    check(!decode_file_chunk(frame.substr(0, frame.size() - 1), parsed, out_payload), "reject truncated");

    // 3. Full loopback transfer + backpressure (-1) + collision deduplication.
    const fs::path temp_root = fs::temp_directory_path() /
        (L"SailframeFT-" + std::to_wstring(GetCurrentProcessId()));
    struct Guard {
        fs::path root;
        ~Guard() {
            std::error_code ec;
            fs::remove_all(root, ec);
        }
    } guard{temp_root};
    const fs::path src_dir = temp_root / L"src";
    const fs::path dst_dir = temp_root / L"dst";
    fs::create_directories(src_dir);
    fs::create_directories(dst_dir);

    const fs::path src_file = src_dir / L"sample.bin";
    std::vector<char> expected(300 * 1024);
    for (size_t i = 0; i < expected.size(); ++i) expected[i] = static_cast<char>((i * 31 + 7) & 0xff);
    {
        std::ofstream out(src_file, std::ios::binary | std::ios::trunc);
        out.write(expected.data(), static_cast<std::streamsize>(expected.size()));
    }
    // Pre-create collision file so receiver must choose "sample (1).bin".
    {
        std::ofstream collision(dst_dir / L"sample.bin", std::ios::binary | std::ios::trunc);
        collision << "existing";
    }

    int busy_inject = 2;
    bool sender_notified = false, receiver_notified = false;
    std::vector<std::pair<std::string, std::string>> to_rx, to_tx;

    FileTransfer sender(src_dir, [&](const char* stream, std::string_view data) -> int {
        if (std::strcmp(stream, file_stream) == 0 && busy_inject > 0) {
            --busy_inject;
            return -1; // Simulate KCP bulk backpressure.
        }
        to_rx.emplace_back(stream, std::string(data));
        return 0;
    }, [&](const std::wstring& title, const std::wstring&) {
        if (title == L"文件已发送") sender_notified = true;
    });

    FileTransfer receiver(dst_dir, [&](const char* stream, std::string_view data) -> int {
        to_tx.emplace_back(stream, std::string(data));
        return 0;
    }, [&](const std::wstring& title, const std::wstring&) {
        if (title == L"已收到文件") receiver_notified = true;
    });

    sender.enqueue_send(src_file);
    for (int step = 0; step < 64 && (!sender_notified || !receiver_notified); ++step) {
        sender.pump_send();
        while (!to_rx.empty()) {
            auto batch = std::move(to_rx);
            to_rx.clear();
            for (const auto& [stream, data] : batch) {
                if (stream == file_stream) receiver.on_data(data);
                else receiver.on_feedback(data);
            }
        }
        while (!to_tx.empty()) {
            auto batch = std::move(to_tx);
            to_tx.clear();
            for (const auto& [stream, data] : batch) {
                if (stream == file_stream) sender.on_data(data);
                else sender.on_feedback(data);
            }
        }
    }
    check(sender_notified && receiver_notified, "both sides notified");
    check(busy_inject == 0, "backpressure retry exercised");
    const fs::path landed = dst_dir / L"sample (1).bin";
    check(fs::exists(landed), "deduplicated filename created");
    check(read_all(landed) == expected, "payload matches byte-for-byte");

    // 4. Cancel cleans up .part file.
    FileTransfer rx_cancel(dst_dir, [](const char*, std::string_view) { return 0; });
    rx_cancel.on_feedback(R"({"type":"file_offer","id":2,"name":"aborted.bin","size":1024,"chunk":32768})");
    const fs::path part_file = dst_dir / L"aborted.bin.2.part";
    check(fs::exists(part_file), "part file created");
    rx_cancel.on_feedback(R"({"type":"file_cancel","id":2,"reason":"user"})");
    check(!fs::exists(part_file), "part file removed on cancel");

    // 5. Dynamic media-pressure yielding adjusts window and per-pump burst.
    int busy_chunks_sent = 0;
    FileTransfer pressured(src_dir, [&](const char* stream, std::string_view) -> int {
        if (std::strcmp(stream, file_stream) == 0) ++busy_chunks_sent;
        return 0;
    });
    pressured.set_media_pressure(true, 80);
    check(pressured.active_window_bytes() == 2ULL * kFileChunkSize, "busy window is 64 KB");
    pressured.enqueue_send(src_file);
    pressured.on_feedback(R"({"type":"file_accept","id":1})");
    check(busy_chunks_sent == 1, "busy pump sends at most 1 chunk");
    pressured.set_media_pressure(false, 10);
    check(pressured.active_window_bytes() == 16ULL * kFileChunkSize, "idle window is 512 KB");

    std::cout << "file_transfer_contract ok\n";
    return 0;
}
