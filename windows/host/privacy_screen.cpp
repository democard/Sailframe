#include "privacy_screen.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <future>
#include <utility>

namespace sailframe {
namespace {
constexpr wchar_t kClassName[] = L"Sailframe.PrivacyCurtain";
constexpr UINT kCloseMsg = WM_APP + 1;
constexpr UINT kRestackMsg = WM_APP + 2;
constexpr UINT_PTR kTopmostTimer = 1;
std::atomic<HWND> g_hook_hwnd{nullptr};

void CALLBACK on_win_event(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (HWND hwnd = g_hook_hwnd.load(std::memory_order_acquire)) {
        PostMessageW(hwnd, kRestackMsg, 0, 0);
    }
}
constexpr int kHotkeyId = 1;
constexpr DWORD kExcludeFromCapture = 0x00000011u;

RECT virtual_bounds() {
    const int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (w > 0 && h > 0) return {x, y, x + w, y + h};
    return {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

struct CurtainContext {
    std::atomic_bool& active;
    std::mutex& hwnd_mutex;
    void*& hwnd_slot;
    const std::function<void()>& on_local_exit;
    HFONT font = nullptr;
};

ATOM ensure_curtain_class(HINSTANCE instance) {
    static const ATOM atom = [instance] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
            auto* ctx = reinterpret_cast<CurtainContext*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (msg == WM_NCCREATE) {
                ctx = static_cast<CurtainContext*>(
                    reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ctx));
            }
            switch (msg) {
            case WM_ERASEBKGND:
                return 1;
            case WM_MOUSEACTIVATE:
                return MA_NOACTIVATE;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC dc = BeginPaint(hwnd, &ps);
                RECT client{};
                GetClientRect(hwnd, &client);
                FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
                if (ctx && ctx->font) {
                    RECT area{client.left, std::max(client.top, client.bottom - 56),
                              client.right, client.bottom - 20};
                    SetBkMode(dc, TRANSPARENT);
                    SetTextColor(dc, RGB(0x2E, 0x36, 0x40));
                    HGDIOBJ old_font = SelectObject(dc, ctx->font);
                    DrawTextW(dc, L"隐私屏已开启 · Ctrl+Alt+Shift+B 退出 · Ctrl+Alt+Shift+D 断开", -1, &area,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                    SelectObject(dc, old_font);
                }
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_TIMER:
                if (w != kTopmostTimer) break;
                [[fallthrough]];
            case kRestackMsg:
                [[fallthrough]];
            case WM_DISPLAYCHANGE: {
                const RECT r = virtual_bounds();
                RECT cur{};
                GetWindowRect(hwnd, &cur);
                const bool resized = (cur.left != r.left || cur.top != r.top ||
                                      cur.right != r.right || cur.bottom != r.bottom);
                SetWindowPos(hwnd, HWND_TOPMOST, r.left, r.top,
                             r.right - r.left, r.bottom - r.top,
                             SWP_NOACTIVATE | SWP_SHOWWINDOW);
                if (msg == WM_DISPLAYCHANGE || resized) InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            case WM_HOTKEY:
                if (w == kHotkeyId) {
                    if (ctx) {
                        ctx->active.store(false);
                        if (ctx->on_local_exit) ctx->on_local_exit();
                    }
                    DestroyWindow(hwnd);
                    return 0;
                }
                break;
            case kCloseMsg:
                DestroyWindow(hwnd);
                return 0;
            case WM_DESTROY:
                KillTimer(hwnd, kTopmostTimer);
                UnregisterHotKey(hwnd, kHotkeyId);
                if (ctx) {
                    ctx->active.store(false);
                    std::lock_guard<std::mutex> lock(ctx->hwnd_mutex);
                    ctx->hwnd_slot = nullptr;
                }
                PostQuitMessage(0);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, w, l);
        };
        wc.hInstance = instance;
        wc.lpszClassName = kClassName;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        return RegisterClassExW(&wc);
    }();
    return atom;
}
} // namespace

PrivacyScreen::PrivacyScreen(std::function<void()> on_local_exit)
    : on_local_exit_(std::move(on_local_exit)) {}

PrivacyScreen::~PrivacyScreen() {
    set_enabled(false);
}

void PrivacyScreen::join_worker() {
    HWND target = nullptr;
    {
        std::lock_guard<std::mutex> lock(hwnd_mutex_);
        target = static_cast<HWND>(hwnd_);
    }
    if (target) PostMessageW(target, kCloseMsg, 0, 0);
    if (worker_.joinable()) worker_.join();
    {
        std::lock_guard<std::mutex> lock(hwnd_mutex_);
        hwnd_ = nullptr;
    }
    active_.store(false);
}

bool PrivacyScreen::set_enabled(bool enabled) {
    if (!enabled) {
        join_worker();
        return true;
    }
    if (active_.load()) return true;
    join_worker();

    std::promise<bool> ready;
    std::future<bool> result = ready.get_future();
    worker_ = std::thread([this, ready = std::move(ready)]() mutable {
        HINSTANCE instance = GetModuleHandleW(nullptr);
        if (!ensure_curtain_class(instance)) {
            ready.set_value(false);
            return;
        }
        CurtainContext ctx{active_, hwnd_mutex_, hwnd_, on_local_exit_, nullptr};
        ctx.font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                               L"Microsoft YaHei UI");

        const RECT bounds = virtual_bounds();
        HWND hwnd = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
                WS_EX_LAYERED | WS_EX_TRANSPARENT,
            kClassName, L"Sailframe Privacy Curtain", WS_POPUP,
            bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
            nullptr, nullptr, instance, &ctx);
        if (!hwnd) {
            if (ctx.font) DeleteObject(ctx.font);
            ready.set_value(false);
            return;
        }
        SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
        if (!SetWindowDisplayAffinity(hwnd, kExcludeFromCapture)) {
            DestroyWindow(hwnd);
            MSG drain{};
            while (PeekMessageW(&drain, nullptr, 0, 0, PM_REMOVE)) {}
            if (ctx.font) DeleteObject(ctx.font);
            ready.set_value(false);
            return;
        }

        RegisterHotKey(hwnd, kHotkeyId, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'B');
        SetTimer(hwnd, kTopmostTimer, 250, nullptr);
        g_hook_hwnd.store(hwnd, std::memory_order_release);
        HWINEVENTHOOK fg_hook = SetWinEventHook(
            EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
            on_win_event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        HWINEVENTHOOK ds_hook = SetWinEventHook(
            EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, nullptr,
            on_win_event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        {
            std::lock_guard<std::mutex> lock(hwnd_mutex_);
            hwnd_ = hwnd;
        }
        active_.store(true);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(hwnd, HWND_TOPMOST, bounds.left, bounds.top,
                     bounds.right - bounds.left, bounds.bottom - bounds.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        ready.set_value(true);

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        g_hook_hwnd.store(nullptr, std::memory_order_release);
        if (fg_hook) UnhookWinEvent(fg_hook);
        if (ds_hook) UnhookWinEvent(ds_hook);
        {
            std::lock_guard<std::mutex> lock(hwnd_mutex_);
            hwnd_ = nullptr;
        }
        active_.store(false);
        if (ctx.font) DeleteObject(ctx.font);
    });

    if (!result.get()) {
        if (worker_.joinable()) worker_.join();
        active_.store(false);
        return false;
    }
    return true;
}

} // namespace sailframe
