#include "power_control.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <algorithm>
#include <cstdio>
#include <cwctype>

namespace sailframe {
namespace {

std::wstring lower_wide(const wchar_t* text) {
    std::wstring out;
    if (!text) return out;
    for (; *text; ++text) {
        out.push_back(static_cast<wchar_t>(std::towlower(*text)));
    }
    return out;
}

bool has_virtual_adapter_tag(const std::wstring& s) {
    for (const wchar_t* tag : {L"meta", L"clash", L"mihomo", L"wintun", L"tap-windows",
                               L"hyper-v", L"wsl", L"vethernet", L"virtualbox", L"vmware",
                               L"docker", L"wireguard", L"zerotier", L"tailscale", L"openvpn"}) {
        if (s.find(tag) != std::wstring::npos) return true;
    }
    return false;
}

bool enable_shutdown_privilege() noexcept {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    const bool ok = LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid) != FALSE &&
                    AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) != FALSE &&
                    GetLastError() == ERROR_SUCCESS;
    CloseHandle(token);
    return ok;
}

} // namespace

std::optional<PowerAction> parse_power_action(std::string_view name) {
    if (name == "lock") return PowerAction::lock;
    if (name == "restart") return PowerAction::restart;
    if (name == "shutdown") return PowerAction::shutdown;
    return {};
}

const char* power_action_name(PowerAction action) noexcept {
    switch (action) {
    case PowerAction::lock: return "lock";
    case PowerAction::restart: return "restart";
    case PowerAction::shutdown: return "shutdown";
    }
    return "";
}

bool execute_power_action(PowerAction action) noexcept {
    if (action == PowerAction::lock) {
        return LockWorkStation() != FALSE;
    }
    if (!enable_shutdown_privilege()) return false;
    const BOOL reboot = action == PowerAction::restart ? TRUE : FALSE;
    return InitiateSystemShutdownExW(
               nullptr, nullptr, 0, FALSE, reboot,
               SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED) != FALSE;
}

std::string format_mac(const uint8_t bytes[6]) {
    char buf[18]{};
    std::snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
                  bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5]);
    return buf;
}

std::vector<std::string> collect_physical_macs() {
    std::vector<std::string> macs;
    ULONG size = 16384;
    std::vector<unsigned char> buffer(size);
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG status = GetAdaptersAddresses(
        AF_UNSPEC, flags, nullptr,
        reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
    if (status == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        status = GetAdaptersAddresses(
            AF_UNSPEC, flags, nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
    }
    if (status != NO_ERROR) return macs;

    for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp) continue;
        if (a->IfType != IF_TYPE_ETHERNET_CSMACD && a->IfType != IF_TYPE_IEEE80211) continue;
        if (a->PhysicalAddressLength != 6) continue;
        const std::wstring name = lower_wide(a->FriendlyName);
        const std::wstring desc = lower_wide(a->Description);
        if (has_virtual_adapter_tag(name) || has_virtual_adapter_tag(desc)) continue;

        bool all_zero = true;
        for (int i = 0; i < 6; ++i) {
            if (a->PhysicalAddress[i] != 0) {
                all_zero = false;
                break;
            }
        }
        if (all_zero) continue;

        std::string mac = format_mac(a->PhysicalAddress);
        if (std::find(macs.begin(), macs.end(), mac) == macs.end()) {
            macs.push_back(std::move(mac));
        }
    }
    return macs;
}

} // namespace sailframe
