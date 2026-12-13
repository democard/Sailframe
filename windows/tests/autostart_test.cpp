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
          "autostart command format");

    check(has_tray_flag(L"\"D:\\a b\\Sailframe.exe\" --tray"), "quoted exe with --tray");
    check(has_tray_flag(L"Sailframe.exe --tray"), "unquoted exe with --tray");
    check(!has_tray_flag(L"Sailframe.exe"), "missing --tray");
    check(!has_tray_flag(L"Sailframe.exe --tray-other"), "prefix mismatch");
    check(!has_tray_flag(nullptr), "null command line");
    check(!has_tray_flag(L""), "empty command line");

    const std::wstring test_subkey =
        L"Software\\SailframeTest-" + std::to_wstring(GetCurrentProcessId());
    struct Guard {
        const std::wstring& subkey;
        ~Guard() { RegDeleteTreeW(HKEY_CURRENT_USER, subkey.c_str()); }
    } cleanup{test_subkey};

    check(!autostart_enabled(sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "initially disabled");
    check(set_autostart(true, sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "enable autostart");
    check(autostart_enabled(L"d:\\sailframe\\sailframe.exe", HKEY_CURRENT_USER,
                            test_subkey.c_str(), L"Sailframe"),
          "case-insensitive match when enabled");
    check(!autostart_enabled(L"D:\\Other\\Sailframe.exe", HKEY_CURRENT_USER,
                             test_subkey.c_str(), L"Sailframe"),
          "different path should not match");
    check(set_autostart(false, sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "disable autostart");
    check(!autostart_enabled(sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "disabled after removal");
    check(set_autostart(false, sample_exe, HKEY_CURRENT_USER, test_subkey.c_str(), L"Sailframe"),
          "idempotent disable");

    std::cout << "autostart_contract ok\n";
    return 0;
}
