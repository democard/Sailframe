#include "network_guard.h"
#include <wlanapi.h>

extern "C" void SailframeSetWsBypassProxy(bool enabled);
extern "C" void SailframeSetIceBypassProxy(bool enabled);

namespace sailframe {

int bitrate_limit_for_quality(int quality) noexcept {
    switch (quality) {
    case 0: return 10'000'000;
    case 1: return 16'000'000;
    case 2:
    default: return 25'000'000;
    }
}

void apply_bypass_proxy(bool enabled) noexcept {
    SailframeSetWsBypassProxy(enabled);
    SailframeSetIceBypassProxy(enabled);
}

WlanScanGuard::WlanScanGuard() noexcept {
    dll_ = LoadLibraryW(L"wlanapi.dll");
    if (!dll_) return;

    using OpenHandleFn = DWORD(WINAPI*)(DWORD, PVOID, PDWORD, PHANDLE);
    using EnumInterfacesFn = DWORD(WINAPI*)(HANDLE, PVOID, PWLAN_INTERFACE_INFO_LIST*);
    using QueryInterfaceFn = DWORD(WINAPI*)(HANDLE, const GUID*, WLAN_INTF_OPCODE, PVOID, PDWORD, PVOID*, PWLAN_OPCODE_VALUE_TYPE);
    using SetWlanInterfaceFn = DWORD(WINAPI*)(HANDLE, const GUID*, WLAN_INTF_OPCODE, DWORD, PVOID, PVOID);

    auto open_fn = reinterpret_cast<OpenHandleFn>(GetProcAddress(dll_, "WlanOpenHandle"));
    auto enum_fn = reinterpret_cast<EnumInterfacesFn>(GetProcAddress(dll_, "WlanEnumInterfaces"));
    auto query_fn = reinterpret_cast<QueryInterfaceFn>(GetProcAddress(dll_, "WlanQueryInterface"));
    auto set_typed_fn = reinterpret_cast<SetWlanInterfaceFn>(GetProcAddress(dll_, "WlanSetInterface"));
    free_fn_ = reinterpret_cast<FreeMemoryFn>(GetProcAddress(dll_, "WlanFreeMemory"));
    close_fn_ = reinterpret_cast<CloseHandleFn>(GetProcAddress(dll_, "WlanCloseHandle"));
    set_fn_ = reinterpret_cast<SetInterfaceFn>(set_typed_fn);

    if (!open_fn || !enum_fn || !query_fn || !set_typed_fn || !free_fn_ || !close_fn_) {
        FreeLibrary(dll_);
        dll_ = nullptr;
        free_fn_ = nullptr;
        close_fn_ = nullptr;
        set_fn_ = nullptr;
        return;
    }

    DWORD negotiated = 0;
    if (open_fn(2, nullptr, &negotiated, &client_) != ERROR_SUCCESS || !client_) {
        client_ = nullptr;
        FreeLibrary(dll_);
        dll_ = nullptr;
        free_fn_ = nullptr;
        close_fn_ = nullptr;
        set_fn_ = nullptr;
        return;
    }

    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    if (enum_fn(client_, nullptr, &list) == ERROR_SUCCESS && list) {
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            const auto& info = list->InterfaceInfo[i];
            if (info.isState != wlan_interface_state_connected) continue;
            DWORD data_size = 0;
            PVOID data = nullptr;
            WLAN_OPCODE_VALUE_TYPE value_type = wlan_opcode_value_type_invalid;
            if (query_fn(client_, &info.InterfaceGuid, wlan_intf_opcode_background_scan_enabled,
                         nullptr, &data_size, &data, &value_type) == ERROR_SUCCESS && data) {
                const BOOL currently_enabled = data_size >= sizeof(BOOL) && *static_cast<const BOOL*>(data) != FALSE;
                free_fn_(data);
                if (currently_enabled) {
                    BOOL disable = FALSE;
                    if (set_typed_fn(client_, &info.InterfaceGuid, wlan_intf_opcode_background_scan_enabled,
                                     sizeof(disable), &disable, nullptr) == ERROR_SUCCESS) {
                        restored_interfaces_.push_back(info.InterfaceGuid);
                    }
                }
            }
        }
        free_fn_(list);
    }
}

WlanScanGuard::~WlanScanGuard() {
    if (client_ && set_fn_) {
        BOOL enable = TRUE;
        for (const GUID& guid : restored_interfaces_) {
            set_fn_(client_, &guid, static_cast<DWORD>(wlan_intf_opcode_background_scan_enabled),
                    sizeof(enable), &enable, nullptr);
        }
    }
    if (client_ && close_fn_) close_fn_(client_, nullptr);
    if (dll_) FreeLibrary(dll_);
}

} // namespace sailframe
