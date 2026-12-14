#include "identity.h"
#include "reconnect.h"
#include "server.h"
#include "server_store.h"
#include "session.h"
#include "trust.h"
#include "ui/autostart.h"
#include <filesystem>
#include <memory>
#include <windows.h>

namespace sailframe {
namespace {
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

    const auto data_dir = app_directory();
    ServerStore server_store;
    server_store.load(data_dir);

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
            reconnect.cancel();
            return;
        }
        if (!configure_trust(*current)) {
            fatal_config_error = true;
            idle.phase = Phase::error;
            idle.message = L"服务器 CA 指纹配置无效，已拒绝连接。";
            return;
        }
        try {
            session = std::make_unique<Session>(*current);
        } catch (...) {
            idle.phase = Phase::error;
            idle.message = L"无法启动连接线程。";
        }
    };

    if (server_store.current()) {
        reconnect.arm();
        start_session();
    } else {
        reconnect.cancel();
    }

    auto handle_error = [&](View current) -> View {
        if (fatal_config_error || !reconnect.enabled() || !server_store.current()) return current;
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
        if (session) {
            auto current = session->snapshot();
            if (current.phase == Phase::waiting || current.phase == Phase::active) {
                reconnect.on_online();
                return current;
            }
            if (current.phase == Phase::idle && session->remote_ended()) {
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

    auto persist_servers = [&] {
        if (server_store.save(data_dir)) return true;
        MessageBoxW(nullptr, L"无法保存服务器配置，请检查本机应用数据目录。",
                    L"Sailframe", MB_ICONERROR);
        return false;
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
            if (server_store.current()) {
                reconnect.arm();
                start_session();
            } else {
                session.reset();
                reconnect.cancel();
                idle = View{};
                apply_server_meta(idle, std::nullopt);
            }
        }
        return true;
    };

    auto act = [&](Action action) -> bool {
        if (action == Action::clear_trust) {
            const auto current = server_store.current();
            if (!current) return false;
            try { clear_device_trust(*current); return true; }
            catch (...) { return false; }
        }
        if (action == Action::start) {
            if (!server_store.current()) return false;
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
        const auto current = server_store.current();
        if (!current) return -1;
        try {
            return static_cast<int>(remove_device_trust(*current, targets));
        } catch (...) {
            return -1;
        }
    };

    const bool start_hidden = has_tray_flag(GetCommandLineW());
    int result = run_window(instance, poll, act, start_hidden, std::move(trust), std::move(servers));
    session.reset();
    CloseHandle(mutex);
    return result;
}
