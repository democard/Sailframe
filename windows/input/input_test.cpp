#include "desktop_input.h"
#include "device.h"

#include <nlohmann/json.hpp>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
struct Recording {
    std::vector<INPUT> inputs;
    std::vector<std::vector<POINTER_TYPE_INFO>> contacts;
    std::vector<POINT> cursor_moves;
    bool active{}, reject_touch{};
    UINT send_limit = UINT_MAX;
    unsigned cancellations{};
} recorded;
} // namespace

// Provide the Device symbols instead of linking any injection code.
namespace sailframe::input {
Device::Device() = default;
Device::~Device() { cancel(); }
RECT Device::desktop() const { return {-1280, -300, 1920, 1080}; }
bool Device::supports_touch() const { return !recorded.reject_touch; }

void Device::move_cursor(int x, int y) { recorded.cursor_moves.push_back({x, y}); }

UINT Device::send(INPUT* events, UINT count) {
    count = (std::min)(count, recorded.send_limit);
    recorded.inputs.insert(recorded.inputs.end(), events, events + count);
    return count;
}

bool Device::touch(const POINTER_TYPE_INFO* points, UINT count) {
    if (!supports_touch()) return false;
    recorded.active = true;
    recorded.contacts.emplace_back(points, points + count);
    return true;
}

void Device::cancel() {
    if (recorded.active) ++recorded.cancellations;
    recorded.active = false;
}
} // namespace sailframe::input

namespace {
using sailframe::DesktopInput;
using Json = nlohmann::json;
constexpr RECT primary{0, 0, 1920, 1080};

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

Json mouse(int flag, int wheel = 0) {
    return {{"type", 0}, {"mouse", {{"x", 0.0}, {"y", 1.0}, {"flag", flag}, {"s", wheel}}}};
}

Json key(int vk, int flag = 0) {
    return {{"type", 1}, {"keyboard", {{"key_value", vk}, {"scan_code", 0},
                                      {"extended", false}, {"flag", flag}}}};
}

Json frame(Json changes) {
    return {{"type", 17}, {"display", 0}, {"contacts", changes}};
}

void reject_wrong_packets() {
    recorded = {};
    DesktopInput input(primary);
    input.receive("keyboard", mouse(0));
    input.receive("control_data", key(VK_ESCAPE));
    input.receive("mouse", key('D'));
    input.receive("mouse", {{"type", 0}, {"mouse", 27}});
    for (Json bad : std::vector<Json>{-0.01, 1.01, "0", std::numeric_limits<double>::quiet_NaN()}) {
        auto event = mouse(0);
        event["mouse"]["x"] = bad;
        input.receive("mouse", event);
        input.receive("mouse", frame({{0, 0, 0.5, bad}}));
    }
    auto event = mouse(1);
    event["mouse"]["flag"] = UINT64_MAX;
    input.receive("mouse", event);
    event = mouse(1);
    event["mouse"]["s"] = UINT64_MAX;
    input.receive("mouse", event);
    input.receive("mouse", mouse(9));
    input.receive("mouse", mouse(3, 1));
    input.receive("mouse", mouse(2));
    input.receive("keyboard", key(VK_PACKET));
    input.receive("keyboard", key('A', 1));
    input.receive("keyboard", key(VK_CONTROL, 2));
    input.receive("keyboard", {{"type", 13}, {"text", std::string("a\0b", 3)}});
    input.receive("keyboard", {{"type", 13}, {"text", "a\xFF"}});
    input.receive("keyboard", {{"type", 13}, {"text", std::string(16385, 'x')}});
    input.receive("mouse", frame({{32, 0, 0, 0}}));
    input.receive("mouse", frame({{0, 0, 0, 0}, {0, 0, 1, 1}}));
    input.receive("mouse", frame({{1, 1, 0, 0}}));
    input.receive("mouse", frame({{1, 0, 0, 0}, {2, 0, 0}}));
    auto other = frame({{0, 0, 0, 0}});
    other["display"] = 1;
    input.receive("mouse", other);
    input.reset();
    check(recorded.inputs.empty() && recorded.contacts.empty(), "rejected packet changed state");
}

void touch_and_wheel() {
    recorded = {};
    DesktopInput input(primary);
    auto& touches = recorded.contacts;
    input.receive("mouse", frame({{31, 0, 0.0, 1.0}}));
    check(touches.size() == 1 && touches[0].size() == 1, "first contact");
    const auto& start = touches[0][0].touchInfo.pointerInfo;
    check(start.pointerType == PT_TOUCH && start.pointerId == 32 && (start.pointerFlags & POINTER_FLAG_DOWN)
          && (start.pointerFlags & POINTER_FLAG_PRIMARY)
          && (touches[0][0].touchInfo.touchMask == (TOUCH_MASK_CONTACTAREA | TOUCH_MASK_PRESSURE))
          && touches[0][0].touchInfo.rcContact.right > touches[0][0].touchInfo.rcContact.left
          && start.ptPixelLocation.x == 1280 && start.ptPixelLocation.y == 1379, "physical coordinates");
    check(recorded.cursor_moves.size() == 1 && recorded.cursor_moves[0].x == 0 &&
          recorded.cursor_moves[0].y == 1079, "tap cursor sync");
    input.receive("mouse", frame({{1, 0, 0.4, 0.6}}));
    check(touches.back().size() == 2 && (touches.back()[1].touchInfo.pointerInfo.pointerFlags &
          (POINTER_FLAG_UPDATE | POINTER_FLAG_PRIMARY))
          && !(touches.back()[0].touchInfo.pointerInfo.pointerFlags & POINTER_FLAG_PRIMARY)
          && recorded.cursor_moves.size() == 1, "stationary finger or secondary primary flag");
    input.receive("mouse", mouse(7, -2));
    input.receive("mouse", mouse(8, 1));
    check(touches.size() == 2 && recorded.inputs.size() == 2, "wheel crossed into touch");
    const auto& vertical = recorded.inputs[0].mi;
    const auto& horizontal = recorded.inputs[1].mi;
    check((vertical.dwFlags & MOUSEEVENTF_WHEEL) && LONG(vertical.mouseData) == -240 &&
          (horizontal.dwFlags & MOUSEEVENTF_HWHEEL) && horizontal.mouseData == 120, "wheel direction");
    check(vertical.dx * 3200 / 65536 == 1280 && vertical.dy * 1380 / 65536 == 1379, "mouse pixel");
    input.receive("mouse", frame({{31, 3, 0.0, 1.0}}));
    check(touches.back()[1].touchInfo.pointerInfo.pointerFlags & POINTER_FLAG_CANCELED, "cancel one");
    std::this_thread::sleep_for(std::chrono::milliseconds(55));
    input.refresh();
    check(touches.size() == 4 && touches.back().size() == 1, "stationary hold refresh");
    input.receive("mouse", frame({{1, 2, 0.5, 0.6}}));
    check(touches.size() == 6 && (touches[4][0].touchInfo.pointerInfo.pointerFlags & POINTER_FLAG_UPDATE)
          && (touches[5][0].touchInfo.pointerInfo.pointerFlags & POINTER_FLAG_UP), "drag final move");
    input.receive("mouse", frame({{0, 0, 0.5, 0.5}}));
    Json extra = Json::array();
    for (int id = 1; id <= 10; ++id) extra.push_back({id, 0, 0.5, 0.5});
    input.receive("mouse", frame(extra));
    input.receive("mouse", frame(Json::array()));
    input.receive("mouse", frame({{0, 1, 0.2, 0.2}}));
    check(touches.size() == 7 && recorded.cancellations == 1, "cancel gesture");
}

void keyboard_and_cleanup() {
    recorded = {};
    auto& sent = recorded.inputs;
    {
        DesktopInput input(primary);
        input.receive("keyboard", key(VK_ESCAPE));
        input.receive("keyboard", key(VK_ESCAPE, 1));
        check(sent.size() == 2 && sent[0].ki.wVk == VK_ESCAPE && (sent[1].ki.dwFlags & KEYEVENTF_KEYUP),
              "Esc mapping");
        input.receive("keyboard", {{"type", 13}, {"text", u8"好🚢\r\n\t"}});
        check(sent.size() == 12 && sent[2].ki.wScan == L'好' && sent[4].ki.wScan == 0xd83d &&
              sent[6].ki.wScan == 0xdea2 && sent[8].ki.wVk == VK_RETURN && sent[10].ki.wVk == VK_TAB,
              "UTF-16, newline and tab");
        sent.clear();
        recorded.send_limit = 1;
        input.receive("keyboard", {{"type", 13}, {"text", "AB"}});
        check(sent.size() == 2 && sent[1].ki.wScan == L'A' && (sent[1].ki.dwFlags & KEYEVENTF_KEYUP),
              "partial commit release");
        sent.clear();
        input.receive("mouse", frame({{0, 0, 0.3, 0.6}}));
        input.receive("mouse", mouse(1));
        input.receive("mouse", mouse(5));
        input.receive("keyboard", key(VK_SHIFT));
        input.receive("keyboard", key(VK_LEFT));
        input.receive("keyboard", key(VK_LEFT));
        check(sent.size() == 5 && (sent.back().ki.dwFlags & KEYEVENTF_EXTENDEDKEY), "navigation repeat");
    }
    check(recorded.cancellations == 1 && sent.size() == 8 &&
          sent[5].mi.dwFlags == (MOUSEEVENTF_LEFTUP | MOUSEEVENTF_MIDDLEUP) &&
          sent[6].ki.wVk == VK_LEFT && sent[7].ki.wVk == VK_SHIFT &&
          (sent[7].ki.dwFlags & KEYEVENTF_KEYUP), "disconnect cleanup");
}

void failed_delivery() {
    recorded = {};
    DesktopInput input(primary);
    recorded.send_limit = 0;
    input.receive("mouse", mouse(3));
    input.receive("keyboard", key('D'));
    recorded.send_limit = 1;
    input.receive("mouse", frame({{0, 0, 0.3, 0.6}}));
    recorded.reject_touch = true;
    input.receive("mouse", frame({{0, 1, 0.4, 0.6}}));
    check(!input.touch_supported() && recorded.cancellations == 1, "touch device failure");
    recorded.reject_touch = false;
    input.receive("mouse", frame({{0, 1, 0.5, 0.6}}));
    input.reset();
    check(recorded.contacts.size() == 1 && recorded.inputs.empty(), "release of undelivered down");
}
} // namespace

int main() {
    try {
        reject_wrong_packets();
        touch_and_wheel();
        keyboard_and_cleanup();
        failed_delivery();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
