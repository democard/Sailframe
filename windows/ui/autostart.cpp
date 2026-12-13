#include "autostart.h"
#include <shellapi.h>
#include <cwchar>
#include <vector>

namespace sailframe {
std::wstring current_executable_path() {
    std::wstring buffer(260, L'\0');
    for (;;) {
        DWORD copied = GetModuleFileNameW(nullptr, &buffer[0], static_cast<DWORD>(buffer.size()));
        if (copied == 0) return {};
        if (copied < buffer.size()) {
            buffer.resize(copied);
            return buffer;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || buffer.size() >= 32768) return {};
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring autostart_command(const std::wstring& exe_path) {
    if (exe_path.empty()) return {};
    return L"\"" + exe_path + L"\" --tray";
}

bool has_tray_flag(const wchar_t* command_line) {
    if (!command_line || !*command_line) return false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(command_line, &argc);
    if (!argv) return false;
    bool found = false;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--tray") == 0) {
            found = true;
            break;
        }
    }
    LocalFree(argv);
    return found;
}

bool autostart_enabled(const std::wstring& exe_path, HKEY root, const wchar_t* subkey,
                       const wchar_t* value_name) {
    const std::wstring target = exe_path.empty() ? current_executable_path() : exe_path;
    const std::wstring expected = autostart_command(target);
    if (expected.empty()) return false;

    DWORD bytes = 0;
    LSTATUS status = RegGetValueW(root, subkey, value_name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes);
    if (status != ERROR_SUCCESS || bytes < sizeof(wchar_t)) return false;

    std::vector<wchar_t> actual(bytes / sizeof(wchar_t) + 1, L'\0');
    DWORD read_bytes = static_cast<DWORD>(actual.size() * sizeof(wchar_t));
    status = RegGetValueW(root, subkey, value_name, RRF_RT_REG_SZ, nullptr, actual.data(), &read_bytes);
    if (status != ERROR_SUCCESS) return false;

    return _wcsicmp(actual.data(), expected.c_str()) == 0;
}

bool set_autostart(bool enabled, const std::wstring& exe_path, HKEY root, const wchar_t* subkey,
                   const wchar_t* value_name) {
    if (!enabled) {
        HKEY key = nullptr;
        LSTATUS open_status = RegOpenKeyExW(root, subkey, 0, KEY_SET_VALUE, &key);
        if (open_status == ERROR_FILE_NOT_FOUND) return true;
        if (open_status != ERROR_SUCCESS) return false;
        LSTATUS del_status = RegDeleteValueW(key, value_name);
        RegCloseKey(key);
        return del_status == ERROR_SUCCESS || del_status == ERROR_FILE_NOT_FOUND;
    }

    const std::wstring target = exe_path.empty() ? current_executable_path() : exe_path;
    const std::wstring command = autostart_command(target);
    if (command.empty()) return false;

    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE,
                                     KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) return false;

    const DWORD bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
    status = RegSetValueExW(key, value_name, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(command.c_str()), bytes);
    RegCloseKey(key);
    return status == ERROR_SUCCESS;
}
} // namespace sailframe
