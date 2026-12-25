#include "device.h"

namespace sailframe::input {
namespace {
// Win10 before 1809 can still use the keyboard and mouse.
const HMODULE user32 = GetModuleHandleW(L"user32.dll");
const auto create = reinterpret_cast<decltype(&CreateSyntheticPointerDevice)>(
    GetProcAddress(user32, "CreateSyntheticPointerDevice"));
const auto inject = reinterpret_cast<decltype(&InjectSyntheticPointerInput)>(
    GetProcAddress(user32, "InjectSyntheticPointerInput"));
const auto destroy = reinterpret_cast<decltype(&DestroySyntheticPointerDevice)>(
    GetProcAddress(user32, "DestroySyntheticPointerDevice"));

bool ordinary_desktop() {
    // Never open or switch to a different desktop on the controller's behalf.
    HDESK desktop = GetThreadDesktop(GetCurrentThreadId());
    BOOL receiving{};
    wchar_t name[32]{};
    return desktop &&
           GetUserObjectInformationW(desktop, UOI_IO, &receiving, sizeof(receiving), nullptr) &&
           receiving &&
           GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), nullptr) &&
           _wcsicmp(name, L"Default") == 0;
}
} // namespace

Device::Device() = default;
Device::~Device() { cancel(); }

RECT Device::desktop() const {
    const auto x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const auto y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    return {x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
}

UINT Device::send(INPUT* events, UINT count) {
    if (!ordinary_desktop()) return 0;
    return SendInput(count, events, sizeof(INPUT));
}

void Device::move_cursor(int x, int y) {
    if (!ordinary_desktop()) return;
    SetCursorPos(x, y);
}

bool Device::supports_touch() const {
    return create && inject && destroy && ordinary_desktop();
}

bool Device::touch(const POINTER_TYPE_INFO* points, UINT count) {
    if (!supports_touch()) return false;
    if (!handle_) handle_ = create(PT_TOUCH, max_contacts, POINTER_FEEDBACK_NONE);
    return handle_ && inject(handle_, points, count);
}

void Device::cancel() {
    if (handle_) destroy(handle_);
    handle_ = nullptr;
}
} // namespace sailframe::input
