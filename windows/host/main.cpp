#include "file_transfer.h"
#include "identity.h"
#include "network_guard.h"
#include "reconnect.h"
#include "server.h"
#include "server_store.h"
#include "session.h"
#include "trust.h"
#include "ui/autostart.h"
#include <filesystem>
#include <memory>
#include <shellapi.h>
#include <windows.h>

namespace sailframe {
namespace {
bool show_running_window() {
    // The mutex exists before the first host loads its backdrop and creates its window.
    constexpr DWORD timeout_ms = 3000;
    const auto started = GetTickCount64();
    for (;;) {
        const auto elapsed = GetTickCount64() - started;
        if (elapsed >= timeout_ms) return false;
        if (HWND window = FindWindowW(L"Sailframe.Host", L"Sailframe")) {
            if (SendMessageTimeoutW(window, show_window_message, 0, 0,
                                    SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT,
                                    timeout_ms - static_cast<DWORD>(elapsed), nullptr) &&
                IsWindowVisible(window) && !IsIconic(window)) {
                return true;
            }
        }
        if (GetTickCount64() - started >= timeout_ms) return false;
        Sleep(50);
    }
}

std::wstring display_server(const ServerProfile& profile) {
    return profile.name + L" · " + wide(profile.endpoint);
}

void apply_server_meta(View& view, const std::optional<ServerProfile>& current) {
    if (current) {
        view.server = display_server(*current);
        view.server_id = wide(current->id);
        view.server_name = current->name;
    } else {
        view.server.clear();
        view.server_id.clear();
        view.server_name.clear();
    }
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
    const bool start_hidden = has_tray_flag(GetCommandLineW());
    auto mutex = CreateMutexExW(nullptr, L"Local\\Sailframe.Host", 0, SYNCHRONIZE);
    if (!mutex) {
        if (!start_hidden) {
            MessageBoxW(nullptr, L"无法检查 Sailframe 是否已运行。", L"Sailframe", MB_ICONERROR);
        }
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        if (start_hidden || show_running_window()) return 0;
        MessageBoxW(nullptr, L"已运行的 Sailframe 未响应打开请求，请稍后重试。",
                    L"Sailframe", MB_ICONWARNING);
        return 1;
    }
    if (MiniRtcConfigureLogging(MiniRtcLogOff, nullptr, nullptr) != 0) {
        MessageBoxW(nullptr, L"无法初始化连接引擎。", L"Sailframe", MB_ICONERROR);
        CloseHandle(mutex);
        return 1;
    }

    const auto data_dir = app_directory();
    ServerStore server_store;
    server_store.load(data_dir);

    auto persist_servers = [&] {
        if (server_store.save(data_dir)) return true;
        MessageBoxW(nullptr, L"无法保存服务器配置，请检查本机应用数据目录。",
                    L"Sailframe", MB_ICONERROR);
        return false;
    };

    View idle;
    apply_server_meta(idle, server_store.current());
    std::unique_ptr<Session> session;
    ReconnectPolicy reconnect;
    bool fatal_config_error = false;

    auto start_session = [&] {
        session.reset();
        fatal_config_error = false;
        idle = View{};
        const auto current = server_store.current();
        apply_server_meta(idle, current);
        if (!current) {
            idle.phase = Phase::idle;
            idle.message = L"请先点击服务器按钮配置信令服务器";
            return;
        }
        if (!configure_trust(*current)) {
            fatal_config_error = true;
            idle.phase = Phase::error;
            idle.message = L"服务器 CA 指纹配置无效，已拒绝连接。";
            return;
        }
        apply_bypass_proxy(bypass_proxy_enabled());
        try {
            session = std::make_unique<Session>(*current);
        } catch (...) {
            idle.phase = Phase::error;
            idle.message = L"无法启动连接线程。";
        }
    };
    start_session();

    auto handle_error = [&](View current) -> View {
        if (fatal_config_error || !reconnect.enabled()) return current;
        const auto now = ReconnectPolicy::Clock::now();
        if (reconnect.poll_retry(now)) {
            start_session();
            return session ? session->snapshot() : idle;
        }
        current.phase = Phase::starting;
        current.message = format_retry_message(
            current.message, reconnect.seconds_remaining(now), reconnect.attempts());
        return current;
    };

    auto poll = [&] {
        auto current = session ? session->snapshot() : idle;
        if (reconnect.resume_if_closed(current.phase == Phase::idle || current.phase == Phase::error)) {
            start_session();
            return session ? session->snapshot() : idle;
        }
        if (session) {
            if (current.phase == Phase::waiting || current.phase == Phase::active) {
                reconnect.on_online();
                return current;
            }
            if (current.phase == Phase::idle && reconnect.enabled() && session->remote_ended()) {
                reconnect.reset_backoff();
                start_session();
                return session ? session->snapshot() : idle;
            }
            if (current.phase == Phase::error) {
                return handle_error(std::move(current));
            }
            return current;
        }
        if (idle.phase == Phase::error) return handle_error(idle);
        return idle;
    };

    auto act = [&](Action action) -> bool {
        if (action == Action::session_unlock) {
            reconnect.on_unlock();
            return true;
        }
        if (action == Action::session_lock) {
            if (session && session->snapshot().phase == Phase::active) {
                reconnect.arm();
                session->act(Action::stop);
            }
            return true;
        }
        if (action == Action::toggle_bypass_proxy) {
            const bool next = !bypass_proxy_enabled();
            set_bypass_proxy_pref(next);
            apply_bypass_proxy(next);
            const auto phase = session ? session->snapshot().phase : idle.phase;
            if (phase == Phase::waiting || phase == Phase::starting || phase == Phase::error) {
                reconnect.arm();
                start_session();
            }
            return true;
        }
        if (action == Action::start) {
            auto phase = poll().phase;
            if (phase != Phase::idle && phase != Phase::error) return false;
            reconnect.arm();
            start_session();
        } else if (action == Action::stop) {
            reconnect.cancel();
            if (session) {
                if (session->snapshot().phase == Phase::error) {
                    session.reset();
                    idle = View{};
                    apply_server_meta(idle, server_store.current());
                    idle.phase = Phase::idle;
                    return true;
                }
                session->act(action);
            } else if (idle.phase == Phase::error && !fatal_config_error) {
                idle.message.clear();
                idle.phase = Phase::idle;
            }
        } else if (session) {
            session->act(action);
        }
        return true;
    };

    ServerManager servers;
    servers.list = [&] {
        std::vector<ServerItem> items;
        for (const auto& profile : server_store.all()) {
            items.push_back({
                wide(profile.id),
                profile.name,
                wide(profile.endpoint),
                !profile.builtin,
            });
        }
        return items;
    };
    servers.select = [&](const std::wstring& id) -> bool {
        const auto utf8_id = detail::wide_to_utf8(id);
        const auto previous = server_store.current();
        if (previous && previous->id == utf8_id) return true;
        if (!server_store.select(utf8_id)) return false;
        if (!persist_servers()) {
            if (previous) server_store.select(previous->id);
            return false;
        }
        reconnect.arm();
        start_session();
        return true;
    };
    servers.save_custom = [&](const CustomServerInput& input) -> bool {
        ServerStore backup = server_store;
        if (!server_store.upsert_custom(input.name, input.host, input.port, input.root_pin)) {
            return false;
        }
        if (!persist_servers()) {
            server_store = std::move(backup);
            return false;
        }
        reconnect.arm();
        start_session();
        return true;
    };
    servers.remove_custom = [&](const std::wstring& id) -> bool {
        const auto utf8_id = detail::wide_to_utf8(id);
        const auto previous = server_store.current();
        const bool removing_current = previous && previous->id == utf8_id;
        ServerStore backup = server_store;
        if (!server_store.remove_custom(utf8_id)) return false;
        if (!persist_servers()) {
            server_store = std::move(backup);
            return false;
        }
        if (removing_current) {
            reconnect.arm();
            start_session();
        }
        return true;
    };

    TrustManager trust;
    trust.list = [&]() -> std::vector<TrustedItem> {
        std::vector<TrustedItem> items;
        const auto current = server_store.current();
        if (!current) return items;
        try {
            for (const auto& device : list_device_trust(*current)) {
                TrustedItem item;
                item.host = device.host;
                item.key = device.key;
                const auto fp = device_key_fingerprint(device.key);
                if (device.controller.size() == 11 && device.controller.rfind("C-", 0) == 0) {
                    item.title = L"设备 " + wide(group_digits(std::string_view(device.controller).substr(2)));
                } else {
                    item.title = L"已信任设备 · " + wide(fp.substr(0, 9));
                }
                item.detail = L"本机 " + wide(group_digits(device.host)) +
                              (device.added.empty() ? L" · 指纹 " + wide(fp) : L" · " + wide(device.added));
                items.push_back(std::move(item));
            }
        } catch (...) {}
        return items;
    };
    trust.remove = [&](const std::vector<std::pair<std::string, std::string>>& targets) -> int {
        const auto current = server_store.current();
        if (!current) return 0;
        try {
            return static_cast<int>(remove_device_trust(*current, targets));
        } catch (...) {
            return -1;
        }
    };

    FileActions file_actions;
    file_actions.send_files = [&](std::vector<std::wstring> paths) {
        if (session) session->send_files(std::move(paths));
    };
    file_actions.open_downloads = [] {
        const auto dir = default_downloads_dir();
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };

    int result = run_window(instance, poll, act, start_hidden,
                            std::move(trust), std::move(file_actions), std::move(servers));
    session.reset();
    CloseHandle(mutex);
    return result;
}