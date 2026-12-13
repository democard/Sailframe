#pragma once
#include <windows.h>
#include <string>

namespace sailframe {
std::wstring current_executable_path();
std::wstring autostart_command(const std::wstring& exe_path);
bool has_tray_flag(const wchar_t* command_line);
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
