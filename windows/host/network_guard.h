#pragma once
#include <windows.h>
#include <vector>

namespace sailframe {

int bitrate_limit_for_quality(int quality) noexcept;
void apply_bypass_proxy(bool enabled) noexcept;

// Pauses Windows WLAN background scanning during an active remote session and
// restores the original interface state on destruction.
class WlanScanGuard final {
public:
    WlanScanGuard() noexcept;
    ~WlanScanGuard();

    WlanScanGuard(const WlanScanGuard&) = delete;
    WlanScanGuard& operator=(const WlanScanGuard&) = delete;

private:
    using CloseHandleFn = DWORD(WINAPI*)(HANDLE, PVOID);
    using FreeMemoryFn = VOID(WINAPI*)(PVOID);
    using SetInterfaceFn = DWORD(WINAPI*)(HANDLE, const GUID*, DWORD, DWORD, PVOID, PVOID);

    HMODULE dll_ = nullptr;
    HANDLE client_ = nullptr;
    CloseHandleFn close_fn_ = nullptr;
    FreeMemoryFn free_fn_ = nullptr;
    SetInterfaceFn set_fn_ = nullptr;
    std::vector<GUID> restored_interfaces_;
};

// Prevents system sleep during an active remote session while allowing normal
// display power-off behavior on idle exit. Must be destroyed on the same thread.
class AwakeGuard final {
public:
    AwakeGuard() noexcept {
        SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    }
    ~AwakeGuard() {
        SetThreadExecutionState(ES_CONTINUOUS);
    }

    AwakeGuard(const AwakeGuard&) = delete;
    AwakeGuard& operator=(const AwakeGuard&) = delete;
};

// Registers the current thread with Windows MMCSS (for example "Games" or
// "Pro Audio") without requiring avrt.lib at link time.
class MmcssThreadGuard final {
public:
    explicit MmcssThreadGuard(const wchar_t* task_name) noexcept {
        if (!task_name || !*task_name) return;
        dll_ = LoadLibraryW(L"avrt.dll");
        if (!dll_) return;
        using SetFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
        auto set_fn = reinterpret_cast<SetFn>(GetProcAddress(dll_, "AvSetMmThreadCharacteristicsW"));
        revert_fn_ = reinterpret_cast<RevertFn>(GetProcAddress(dll_, "AvRevertMmThreadCharacteristics"));
        if (!set_fn || !revert_fn_) {
            FreeLibrary(dll_);
            dll_ = nullptr;
            revert_fn_ = nullptr;
            return;
        }
        DWORD task_index = 0;
        handle_ = set_fn(task_name, &task_index);
        if (!handle_) {
            FreeLibrary(dll_);
            dll_ = nullptr;
            revert_fn_ = nullptr;
        }
    }

    ~MmcssThreadGuard() {
        if (handle_ && revert_fn_) revert_fn_(handle_);
        if (dll_) FreeLibrary(dll_);
    }

    MmcssThreadGuard(const MmcssThreadGuard&) = delete;
    MmcssThreadGuard& operator=(const MmcssThreadGuard&) = delete;

private:
    using RevertFn = BOOL(WINAPI*)(HANDLE);

    HMODULE dll_ = nullptr;
    HANDLE handle_ = nullptr;
    RevertFn revert_fn_ = nullptr;
};

} // namespace sailframe
