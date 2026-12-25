#pragma once
#include <windows.h>
#include <string>

namespace sailframe {
std::wstring current_executable_path();
std::wstring autostart_command(const std::wstring& exe_path, bool silent = true);
bool has_tray_flag(const wchar_t* command_line);
bool is_process_elevated();
bool autostart_silent(
    HKEY root = HKEY_CURRENT_USER,
    const wchar_t* prefs_subkey = L"Software\\Sailframe");
bool set_autostart_silent(
    bool silent,
    const std::wstring& exe_path = {},
    HKEY root = HKEY_CURRENT_USER,
    const wchar_t* run_subkey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
    const wchar_t* value_name = L"Sailframe",
    const wchar_t* prefs_subkey = L"Software\\Sailframe");
bool bypass_proxy_enabled(
    HKEY root = HKEY_CURRENT_USER,
    const wchar_t* prefs_subkey = L"Software\\Sailframe");
bool set_bypass_proxy_pref(
    bool enabled,
    HKEY root = HKEY_CURRENT_USER,
    const wchar_t* prefs_subkey = L"Software\\Sailframe");
bool migrate_autostart_if_needed(const std::wstring& exe_path = {});
bool autostart_enabled(
    const std::wstring& exe_path = {},
    HKEY root = HKEY_CURRENT_USER,
    const wchar_t* subkey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
    const wchar_t* value_name = L"Sailframe");
bool set_autostart(
    bool enabled,
    const std::wstring& exe_path = {},
    HKEY root = HKEY_CURRENT_USER,
    const wchar_t* subkey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
    const wchar_t* value_name = L"Sailframe");
} // namespace sailframe
