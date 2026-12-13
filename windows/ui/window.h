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
    std::wstring server, server_id, id, password, remote, route, message;
    int rtt = -1, fps = 0;
    bool trustable = false;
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

enum class Action { start, stop, accept, reject, clear_trust, select_primary, select_secondary };

constexpr UINT show_window_message = WM_APP + 2;

int run_window(HINSTANCE, std::function<View()> poll, std::function<bool(Action)> act,
               bool start_hidden = false, TrustManager trust = {});
} // namespace sailframe
