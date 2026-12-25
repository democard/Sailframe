#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace sailframe {
enum class Phase { idle, starting, waiting, request, active, stopping, error };

struct View {
    Phase phase = Phase::idle;
    std::wstring server, server_id, server_name, id, password, remote, route, message;
    int rtt = -1, fps = 0;
    bool trustable = false;
    uint64_t notice_seq = 0;
    std::wstring notice_title, notice_body;
};

struct TrustedItem {
    std::string host;
    std::string key;
    std::wstring title;
    std::wstring detail;
};

struct TrustManager {
    std::function<std::vector<TrustedItem>()> list;
    std::function<int(const std::vector<std::pair<std::string, std::string>>&)> remove;
};

struct FileActions {
    std::function<void(std::vector<std::wstring>)> send_files;
    std::function<void()> open_downloads;
};

struct ServerItem {
    std::wstring id;
    std::wstring name;
    std::wstring endpoint;
    bool custom = false;
};

struct CustomServerInput {
    std::wstring name;
    std::string host;
    int port = 9090;
    std::string root_pin;
};

struct ServerManager {
    std::function<std::vector<ServerItem>()> list;
    std::function<bool(const std::wstring& id)> select;
    std::function<bool(const CustomServerInput&)> save_custom;
    std::function<bool(const std::wstring& id)> remove_custom;
};

enum class Action { start, stop, accept, reject, clear_trust,
                    session_lock, session_unlock, toggle_bypass_proxy };

constexpr UINT show_window_message = WM_APP + 2;

int run_window(HINSTANCE, std::function<View()> poll, std::function<bool(Action)> act,
               bool start_hidden = false, TrustManager trust = {},
               FileActions files = {}, ServerManager servers = {});
} // namespace sailframe