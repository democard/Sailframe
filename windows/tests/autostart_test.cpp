#include "ui/autostart.h"
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
} // namespace

int main() {
    using namespace sailframe;

    const std::wstring sample_exe = L"D:\\Sailframe\\Sailframe.exe";
    check(autostart_command(L"").empty(), "empty exe path");
    check(autostart_command(sample_exe) == L"\"D:\\Sailframe\\Sailframe.exe\" --tray",
          "autostart silent command format");
    check(autostart_command(sample_exe, false) == L"\"D:\\Sailframe\\Sailframe.exe\"",
          "autostart visible command format");

    check(has_tray_flag(L"\"D:\\a b\\Sailframe.exe\" --tray"), "quoted exe with --tray");
    check(has_tray_flag(L"Sailframe.exe --tray"), "unquoted exe with --tray");
    check(!has_tray_flag(L"Sailframe.exe"), "missing --tray");
    check(!has_tray_flag(L"Sailframe.exe --tray-other"), "prefix mismatch");
    check(!has_tray_flag(nullptr), "null command line");
    check(!has_tray_flag(L""), "empty command line");

    const std::wstring test_subkey =
        L"Software\\SailframeTest-" + std::to_wstring(GetCurrentProcessId());
    const std::wstring prefs_subkey = test_subkey + L"\\Prefs";
    struct Guard {
        const std::wstring& subkey;
        ~Guard() { RegDeleteTreeW(HKEY_CURRENT_USER, subkey.c_str()); }
    } cleanup{test_subkey};

    check(autostart_silent(HKEY_CURRENT_USER, prefs_subkey.c_str()), "silent defaults true");
    check(set_autostart_silent(false, sample_exe, HKEY_CURRENT_USER,
                               test_subkey.c_str(), L"Sailframe", prefs_subkey.c_str()),
          "persist silent false while disabled");
    check(!autostart_silent(HKEY_CURRENT_USER, prefs_subkey.c_str()), "silent persisted false");
    check(set_autostart_silent(true, sample_exe, HKEY_CURRENT_USER,
                               test_subkey.c_str(), L"Sailframe", prefs_subkey.c_str()),
          "persist silent true while disabled");
    check(autostart_silent(HKEY_CURRENT_USER, prefs_subkey.c_str()), "silent persisted true");

    check(bypass_proxy_enabled(HKEY_CURRENT_USER, prefs_subkey.c_str()),
          "bypass proxy defaults true");
    check(set_bypass_proxy_pref(false, HKEY_CURRENT_USER, prefs_subkey.c_str()),
          "persist bypass proxy false");
    check(!bypass_proxy_enabled(HKEY_CURRENT_USER, prefs_subkey.c_str()),
          "bypass proxy persisted false");
    check(set_bypass_proxy_pref(true, HKEY_CURRENT_USER, prefs_subkey.c_str()),
          "persist bypass proxy true");
    check(bypass_proxy_enabled(HKEY_CURRENT_USER, prefs_subkey.c_str()),
          "bypass proxy persisted true");

    check(!autostart_enabled(sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "initially disabled");
    check(set_autostart(true, sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "enable autostart");
    check(autostart_enabled(L"d:\\sailframe\\sailframe.exe", HKEY_CURRENT_USER,
                            test_subkey.c_str(), L"Sailframe"),
          "case-insensitive match when enabled");
    check(set_autostart_silent(false, sample_exe, HKEY_CURRENT_USER,
                               test_subkey.c_str(), L"Sailframe", prefs_subkey.c_str()),
          "toggle silent off while enabled");
    check(autostart_enabled(sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "enabled remains true without --tray");
    wchar_t cmd[512]{};
    DWORD bytes = sizeof(cmd);
    check(RegGetValueW(HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe", RRF_RT_REG_SZ,
                       nullptr, cmd, &bytes) == ERROR_SUCCESS,
          "read updated Run command");
    check(std::wstring(cmd) == L"\"D:\\Sailframe\\Sailframe.exe\"",
          "Run command dropped --tray");
    check(set_autostart_silent(true, sample_exe, HKEY_CURRENT_USER,
                               test_subkey.c_str(), L"Sailframe", prefs_subkey.c_str()),
          "toggle silent on while enabled");
    bytes = sizeof(cmd);
    check(RegGetValueW(HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe", RRF_RT_REG_SZ,
                       nullptr, cmd, &bytes) == ERROR_SUCCESS,
          "read restored Run command");
    check(std::wstring(cmd) == L"\"D:\\Sailframe\\Sailframe.exe\" --tray",
          "Run command restored --tray");
    check(!autostart_enabled(L"D:\\Other\\Sailframe.exe", HKEY_CURRENT_USER,
                             test_subkey.c_str(), L"Sailframe"),
          "different path should not match");
    check(set_autostart(false, sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "disable autostart");
    check(!autostart_enabled(sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "disabled after removal");
    check(set_autostart(false, sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "idempotent disable");
    (void)is_process_elevated();

    std::cout << "autostart_contract ok\n";
    return 0;
}
