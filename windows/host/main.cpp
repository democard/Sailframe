#include "identity.h"
#include "server.h"
#include "session.h"
#include "server_selection.h"
#include "trust.h"
#include "ui/autostart.h"
#include <filesystem>
#include <fstream>
#include <memory>
#include <windows.h>

namespace sailframe {
namespace {
std::string load_server_profile_id() {
    try {
        std::ifstream input(app_directory() / L"server-profile.txt", std::ios::binary);
        std::string id;
        if (input >> id) return id;
    } catch (...) {}
    return {};
}

bool save_server_profile(const ServerProfile& profile) {
    try {
        const auto directory = app_directory();
        std::filesystem::create_directories(directory);
        const auto path = directory / L"server-profile.txt";
        auto next = path;
        next += L".new";
        std::ofstream output(next, std::ios::binary | std::ios::trunc);
        output << profile.id;
        output.close();
        return output && MoveFileExW(next.c_str(), path.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    } catch (...) {
        return false;
    }
}

std::wstring display_server(const ServerProfile& profile) {
    return std::wstring(profile.name) + L" · " + wide(profile.endpoint);
}

std::string group_digits(std::string_view digits) {
    if (digits.size() != 9) return std::string(digits);
    return std::string(digits.substr(0, 3)) + " " +
           std::string(digits.substr(3, 3)) + " " + std::string(digits.substr(6, 3));
}
} // namespace
} // namespace sailframe

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    using namespace sailframe;
    auto mutex = CreateMutexW(nullptr, FALSE, L"Local\\Sailframe.Host");
    if (!mutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (auto window = FindWindowW(L"Sailframe.Host", L"Sailframe")) {
            PostMessageW(window, show_window_message, 0, 0);
        }
        CloseHandle(mutex);
        return 0;
    }
    if (MiniRtcConfigureLogging(MiniRtcLogOff, nullptr, nullptr) != 0) {
        MessageBoxW(nullptr, L"无法初始化连接引擎。", L"Sailframe", MB_ICONERROR);
        CloseHandle(mutex);
        return 1;
    }

    ServerSelection selection;
    selection.restore(load_server_profile_id());
    auto selected = [&]() -> const ServerProfile& { return selection.current(); };
    View idle;
    idle.server = display_server(selected());
    idle.server_id = wide(selected().id);
    std::unique_ptr<Session> session;
    auto start_session = [&] {
        session.reset();
        idle = View{};
        idle.server = display_server(selected());
        idle.server_id = wide(selected().id);
        if (!configure_trust(selected())) {
            idle.phase = Phase::error;
            idle.message = L"服务器 CA 指纹配置无效，已拒绝连接。";
            return;
        }
        try {
            session = std::make_unique<Session>(selected());
        } catch (...) {
            idle.phase = Phase::error;
            idle.message = L"无法启动连接线程。";
        }
    };
    start_session();
    auto poll = [&] {
        if (session) {
            auto current = session->snapshot();
            if (current.phase == Phase::idle && session->remote_ended()) {
                start_session();
                return session ? session->snapshot() : idle;
            }
            return current;
        }
        return idle;
    };
    auto choose_server = [&](const ServerProfile& next) -> bool {
        if (selected().id == std::string_view(next.id)) return true;
        const auto result = selection.select(next.id, false,
            [](const ServerProfile&) { return true; },
            [&](const ServerProfile& candidate) {
                if (save_server_profile(candidate)) return true;
                MessageBoxW(nullptr, L"无法保存服务器选择，请检查本机应用数据目录。",
                            L"Sailframe", MB_ICONERROR);
                return false;
            });
        if (result == ServerSelectionResult::rejected) return false;
        if (result == ServerSelectionResult::changed) start_session();
        return true;
    };
    auto act = [&](Action action) -> bool {
        if (action == Action::clear_trust) {
            try { clear_device_trust(selected()); return true; }
            catch (...) { return false; }
        }
        if (action == Action::select_primary) return choose_server(server_profiles[0]);
        if (action == Action::select_secondary) return choose_server(server_profiles[1]);
        if (action == Action::start) {
            auto phase = poll().phase;
            if (phase != Phase::idle && phase != Phase::error) return false;
            start_session();
        } else if (session) {
            session->act(action);
        }
        return true;
    };
    TrustManager trust;
    trust.list = [&]() -> std::vector<TrustedItem> {
        std::vector<TrustedItem> items;
        try {
            for (const auto& device : list_device_trust(selected())) {
                TrustedItem item;
                item.host = device.host;
                item.key = device.key;
                const auto fp = device_key_fingerprint(device.key);
                if (device.controller.size() == 11 && device.controller.rfind("C-", 0) == 0) {
                    item.title = L"平板 " + wide(group_digits(std::string_view(device.controller).substr(2)));
                } else {
                    item.title = L"已信任平板 · " + wide(fp.substr(0, 9));
                }
                item.detail = L"本机 " + wide(group_digits(device.host)) +
                              (device.added.empty() ? L" · 指纹 " + wide(fp) : L" · " + wide(device.added));
                items.push_back(std::move(item));
            }
        } catch (...) {}
        return items;
    };
    trust.remove = [&](const std::vector<std::pair<std::string, std::string>>& targets) -> int {
        try {
            return static_cast<int>(remove_device_trust(selected(), targets));
        } catch (...) {
            return -1;
        }
    };
    const bool start_hidden = has_tray_flag(GetCommandLineW());
    int result = run_window(instance, poll, act, start_hidden, std::move(trust));
    session.reset();
    CloseHandle(mutex);
    return result;
}
