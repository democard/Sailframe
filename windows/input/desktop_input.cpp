#include "desktop_input.h"
#include "device.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <optional>
#include <vector>

namespace sailframe {
namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

const Json& field(const Json& object, const char* key) {
    static const Json missing;
    const auto it = object.find(key);
    return it == object.end() ? missing : *it;
}

// Check before narrowing: JSON supports both signed and unsigned 64-bit integers.
constexpr int invalid = -32768;
int integer(const Json& value) {
    if (!value.is_number_integer()) return invalid;
    const double n = value.get<double>();
    return n >= -32767 && n <= 32767 ? static_cast<int>(n) : invalid;
}

// Wire coordinates span Display1; synthetic pointer and absolute mouse input
// both need coordinates relative to the entire virtual desktop's origin.
std::optional<POINT> position(RECT screen, RECT desktop, const Json& x, const Json& y) {
    if (!x.is_number() || !y.is_number()) return {};
    const double u = x.get<double>(), v = y.get<double>();
    if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1)) return {};
    if (screen.left < desktop.left || screen.top < desktop.top ||
        screen.right > desktop.right || screen.bottom > desktop.bottom ||
        screen.left >= screen.right || screen.top >= screen.bottom) return {};

    auto pixel = [](double value, LONG extent) {
        return (std::min)(LONG(value * extent), extent - 1);
    };
    return POINT{screen.left - desktop.left + pixel(u, screen.right - screen.left),
                 screen.top - desktop.top + pixel(v, screen.bottom - screen.top)};
}

LONG absolute(LONG pixel, LONG extent) {
    // SendInput maps to floor(normalized * extent / 65536). Aim at the
    // pixel's center so fractional scaling never crosses the adjacent edge.
    return static_cast<LONG>((2LL * pixel + 1) * 32768 / extent);
}

constexpr DWORD mouse_flags[] = {
    0, MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP, MOUSEEVENTF_RIGHTDOWN,
    MOUSEEVENTF_RIGHTUP, MOUSEEVENTF_MIDDLEDOWN, MOUSEEVENTF_MIDDLEUP,
    MOUSEEVENTF_WHEEL, MOUSEEVENTF_HWHEEL
};

bool supported_key(int vk) {
    // Android WinKeys emits logical keys only. Text uses its own UTF-8 frame.
    return vk == VK_BACK || vk == VK_TAB || vk == VK_RETURN ||
           (vk >= VK_SHIFT && vk <= VK_CAPITAL) || vk == VK_ESCAPE ||
           (vk >= VK_SPACE && vk <= VK_DOWN) || (vk >= VK_SNAPSHOT && vk <= VK_DELETE) ||
           (vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z') || vk == VK_LWIN ||
           (vk >= VK_NUMPAD0 && vk <= VK_F12) || vk == VK_NUMLOCK || vk == VK_SCROLL ||
           (vk >= VK_OEM_1 && vk <= VK_OEM_3) || (vk >= VK_OEM_4 && vk <= VK_OEM_7);
}

INPUT key_event(int vk, bool up) {
    INPUT event{};
    event.type = INPUT_KEYBOARD;
    auto& key = event.ki;
    key.wVk = static_cast<WORD>(vk);
    const UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
    key.wScan = LOBYTE(scan);
    if (HIBYTE(scan) == 0xe0 || (vk >= VK_PRIOR && vk <= VK_DOWN) ||
        vk == VK_INSERT || vk == VK_DELETE || vk == VK_NUMLOCK || vk == VK_DIVIDE)
        key.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    if (up) key.dwFlags |= KEYEVENTF_KEYUP;
    return event;
}

void text(input::Device& device, const Json& value) {
    const auto* bytes = value.get_ptr<const std::string*>();
    if (!bytes || bytes->empty() || bytes->size() > 16384 || bytes->find('\0') != std::string::npos)
        return;
    std::wstring chars(bytes->size(), L'\0');
    const int size = static_cast<int>(bytes->size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes->data(), size,
                                          chars.data(), size);
    if (!count) return;

    std::vector<INPUT> batch;
    batch.reserve(2 * count);
    for (int i = 0; i < count; ++i) {
        INPUT event{};
        event.type = INPUT_KEYBOARD;
        const wchar_t ch = chars[i];
        if (ch == L'\r' || ch == L'\n' || ch == L'\t') {
            event.ki.wVk = ch == L'\t' ? VK_TAB : VK_RETURN;
            if (ch == L'\r' && i + 1 < count && chars[i + 1] == L'\n') ++i;
        } else {
            event.ki.wScan = ch;
            event.ki.dwFlags = KEYEVENTF_UNICODE;
        }
        batch.push_back(event);
        event.ki.dwFlags |= KEYEVENTF_KEYUP;
        batch.push_back(event);
    }
    const UINT sent = device.send(batch.data(), static_cast<UINT>(batch.size()));
    // A partial send ending in a down needs its paired up, not a replay.
    if (sent % 2 && sent < batch.size()) device.send(&batch[sent]);
}

enum Phase { down, move, up, cancel, inactive };
struct Finger {
    POINT point{};
    Phase phase = inactive;
};
using Fingers = std::array<Finger, 32>; // Android pointer IDs range from 0 to 31.

class Touch {
public:
    void apply(input::Device& device, RECT bounds, const Json& changes) {
        if (!changes.is_array() || changes.size() > input::max_contacts) return;
        if (changes.empty()) return clear(device);

        // Android sends only changed contacts on edges. Windows needs one
        // complete frame including the fingers that didn't move.
        const RECT desktop = device.desktop();
        Fingers next = fingers_;
        std::bitset<32> seen;
        bool last_move = false;
        for (const auto& item : changes) {
            if (!item.is_array() || item.size() != 4) return;
            int id = integer(item[0]), phase = integer(item[1]);
            if (id < 0 || id > 31 || seen[id] || phase < down || phase > cancel) return;
            seen.set(id);
            const auto point = position(bounds, desktop, item[2], item[3]);
            auto& finger = next[id];
            if (!point || (phase == down) != (finger.phase == inactive)) return;
            if (phase == up && (finger.point.x != point->x || finger.point.y != point->y))
                last_move = true;
            finger = {*point, static_cast<Phase>(phase)};
        }

        // An up must match the previous position, even when the last motion
        // was coalesced into the lift packet on Android.
        if (last_move) {
            const auto contacts = std::count_if(next.begin(), next.end(),
                [](const Finger& finger) { return finger.phase != inactive; });
            if (contacts > input::max_contacts) return;
            auto drag = fingers_;
            for (size_t i = 0; i < next.size(); ++i)
                if (next[i].phase == up) drag[i].point = next[i].point;
            if (!publish(device, drag, desktop)) return;
        }
        publish(device, next, desktop);
    }

    void refresh(input::Device& device) {
        if (active_ && Clock::now() >= due_) publish(device, fingers_, device.desktop());
    }

    void clear(input::Device& device) {
        device.cancel();
        fingers_ = {};
        active_ = false;
        primary_id_ = -1;
    }

private:
    bool publish(input::Device& device, Fingers next, RECT desktop) {
        constexpr auto active = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
        constexpr POINTER_FLAGS flags[] = {
            POINTER_FLAG_DOWN | active, POINTER_FLAG_UPDATE | active,
            POINTER_FLAG_UP, POINTER_FLAG_UP | POINTER_FLAG_CANCELED
        };
        int down_count = 0;
        int first_down_id = -1;
        for (UINT id = 0; id < next.size(); ++id) {
            if (next[id].phase == down) {
                if (first_down_id < 0) first_down_id = static_cast<int>(id);
                ++down_count;
            }
        }
        if (!active_ && first_down_id >= 0) {
            primary_id_ = first_down_id;
            // Sync OS cursor before a fresh single-finger tap so legacy controls
            // and menus reading cursor position respond at the tapped point.
            if (down_count == 1) {
                const auto& pt = next[first_down_id].point;
                device.move_cursor(desktop.left + pt.x, desktop.top + pt.y);
            }
        } else if (primary_id_ >= 0 && next[primary_id_].phase == inactive) {
            primary_id_ = first_down_id;
        }

        std::array<POINTER_TYPE_INFO, input::max_contacts> frame{};
        UINT count = 0;
        bool remains = false;
        bool clear_primary = false;
        for (UINT id = 0; id < next.size(); ++id) {
            auto& finger = next[id];
            if (finger.phase == inactive) continue;
            if (count == frame.size()) return false;
            auto& pointer = frame[count++];
            pointer.type = PT_TOUCH;
            pointer.touchInfo.touchMask = TOUCH_MASK_CONTACTAREA | TOUCH_MASK_PRESSURE;
            pointer.touchInfo.pressure = 512;
            pointer.touchInfo.rcContact = {
                finger.point.x - 2, finger.point.y - 2,
                finger.point.x + 2, finger.point.y + 2
            };
            auto& info = pointer.touchInfo.pointerInfo;
            info.pointerType = PT_TOUCH;
            info.pointerId = id + 1;
            info.ptPixelLocation = finger.point;
            info.pointerFlags = flags[finger.phase];
            if (static_cast<int>(id) == primary_id_) {
                info.pointerFlags |= POINTER_FLAG_PRIMARY;
                if (finger.phase >= up) clear_primary = true;
            }
            finger.phase = finger.phase >= up ? inactive : move;
            remains |= finger.phase == move;
        }
        if (!device.touch(frame.data(), count)) {
            clear(device);
            return false;
        }
        fingers_ = next;
        active_ = remains;
        if (clear_primary || !remains) primary_id_ = -1;
        due_ = Clock::now() + std::chrono::milliseconds(48);
        return true;
    }

    Fingers fingers_{};
    bool active_{};
    int primary_id_ = -1;
    Clock::time_point due_{};
};
} // namespace

struct DesktopInput::State {
    explicit State(RECT bounds) : screen(bounds) { keys.reserve(256); }

    void mouse(const Json& body) {
        const int flag = integer(field(body, "flag"));
        const int ticks = integer(field(body, "s"));
        if (flag < 0 || flag > 8 || ticks == invalid || (flag >= 7) != (ticks != 0)) return;
        const auto desktop = device.desktop();
        const auto point = position(screen, desktop, field(body, "x"), field(body, "y"));
        if (!point) return;
        const bool button = flag >= 1 && flag <= 6;
        const int index = (flag - 1) / 2;
        const bool press = flag % 2 != 0;
        if (button && buttons[index] == press) return;

        INPUT event{};
        event.type = INPUT_MOUSE;
        event.mi.dx = absolute(point->x, desktop.right - desktop.left);
        event.mi.dy = absolute(point->y, desktop.bottom - desktop.top);
        event.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE |
                           MOUSEEVENTF_VIRTUALDESK | mouse_flags[flag];
        event.mi.mouseData = static_cast<DWORD>(ticks * WHEEL_DELTA);
        if (device.send(&event) && button) buttons[index] = press;
    }

    void key(const Json& body) {
        const int vk = integer(field(body, "key_value"));
        const int flag = integer(field(body, "flag"));
        if (!supported_key(vk) || (flag != 0 && flag != 1)) return;
        const bool release = flag == 1;
        auto held = std::find(keys.begin(), keys.end(), vk);
        if (release && held == keys.end()) return;
        auto event = key_event(vk, release);
        if (!device.send(&event)) return;
        if (release) keys.erase(held);
        else if (held == keys.end()) keys.push_back(vk); // Allow key repeat.
    }

    void reset() {
        touch.clear(device);
        INPUT release{};
        release.type = INPUT_MOUSE;
        for (int i = 0; i < 3; ++i)
            if (buttons[i]) release.mi.dwFlags |= mouse_flags[i * 2 + 2];
        if (release.mi.dwFlags) device.send(&release);
        buttons = {};
        for (auto it = keys.rbegin(); it != keys.rend(); ++it) {
            auto event = key_event(*it, true);
            device.send(&event);
        }
        keys.clear();
    }

    RECT screen;
    input::Device device;
    Touch touch;
    std::array<bool, 3> buttons{};
    std::vector<int> keys;
};

DesktopInput::DesktopInput(RECT bounds) : state_(std::make_unique<State>(bounds)) {}
DesktopInput::~DesktopInput() { reset(); }
bool DesktopInput::touch_supported() const { return state_->device.supports_touch(); }
void DesktopInput::reset() { state_->reset(); }
void DesktopInput::refresh() { state_->touch.refresh(state_->device); }

void DesktopInput::receive(std::string_view channel, const Json& packet) {
    const int type = integer(field(packet, "type"));
    if (channel == "mouse") {
        if (type == 0) state_->mouse(field(packet, "mouse"));
        if (type == 17 && integer(field(packet, "display")) == 0)
            state_->touch.apply(state_->device, state_->screen, field(packet, "contacts"));
    } else if (channel == "keyboard") {
        if (type == 1) state_->key(field(packet, "keyboard"));
        if (type == 13) text(state_->device, field(packet, "text"));
    }
}
} // namespace sailframe
