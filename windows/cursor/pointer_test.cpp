#include "pointer.h"
#include <wincrypt.h>
#include <nlohmann/json.hpp>
#include <iostream>
#include <vector>

using sailframe::Pointer;
using nlohmann::json;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void check_image(const json& image, HCURSOR cursor) {
    require(image.at("type") == 20 && image.at("encoding") == "png" &&
            image.at("image_id").is_string(), "invalid cursor envelope");
    ICONINFO info{};
    require(GetIconInfo(cursor, &info), "stock cursor metadata");
    if (info.hbmColor) DeleteObject(info.hbmColor);
    if (info.hbmMask) DeleteObject(info.hbmMask);
    require(image.at("hotspot_x") == info.xHotspot && image.at("hotspot_y") == info.yHotspot,
            "wrong hotspot");
    const auto data = image.at("data").get<std::string>();
    require(!data.empty() && data.size() <= 65536 && data.size() % 4 == 0, "base64 bounds");
    DWORD size = DWORD(data.size());
    std::vector<BYTE> png(size);
    require(CryptStringToBinaryA(data.data(), size, CRYPT_STRING_BASE64, png.data(), &size,
                                 nullptr, nullptr), "base64 encoding");
    require(size >= 45 && memcmp(png.data(), "\x89PNG\r\n\x1a\n", 8) == 0 &&
            memcmp(png.data() + size - 8, "IEND\xae\x42\x60\x82", 8) == 0, "PNG structure");
    auto dimension = [&](size_t i) {
        return (png[i] << 24) | (png[i+1] << 16) | (png[i+2] << 8) | png[i+3];
    };
    require(image.at("width") == dimension(16) && image.at("height") == dimension(20),
            "wrong PNG size");
}

void test() {
    Pointer pointer({-100, 30, 100, 130});
    CURSORINFO info{sizeof(CURSORINFO), CURSOR_SHOWING, LoadCursorW(nullptr, IDC_ARROW), {-100, 30}};
    std::vector<json> images, states;
    auto send = [&](std::string_view channel, std::string_view payload) {
        auto packet = json::parse(payload);
        if (channel == "cursor_image") {
            check_image(packet, info.hCursor);
            images.push_back(packet);
        } else {
            require(channel == "mouse" && packet.at("type") == 8, "wrong channel");
            states.push_back(packet.at("cursor_state"));
            require(states.back().at("seq") == states.size(), "state order");
        }
        return true;
    };
    auto sample = [&] { pointer.publish(info, send); };
    sample();
    sample();
    require(images.size() == 1 && states.size() == 1 && states.back()["x"] == 0 &&
            states.back()["image_id"] == images.back()["image_id"], "initial state / deduplication");

    pointer.remote_motion();
    info.ptScreenPos = {99, 129};
    sample();
    require(states.size() == 1, "echoed tablet motion");
    info.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    sample();
    require(states.size() == 2 && images.size() == 2 && states.back()["shape"] == 7 &&
            !states.back().at("position_update") && !states.back().contains("x"),
            "shape during remote movement");
    Sleep(350);
    sample();
    require(states.back()["x"] == 1 && states.back()["y"] == 1, "movement reconciliation");
    info.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    sample();
    require(images.size() == 2 && states.back()["image_id"] == images.front()["image_id"],
            "repeated theme transfer");

    auto sent = states.size();
    info.ptScreenPos.x = 100;
    sample();
    require(states.size() == sent, "blink on transient hide");
    Sleep(75);
    sample();
    require(states.back()["render_mode"] == 3 && !states.back().contains("x"), "outside bounds");
    info.ptScreenPos.x = 0;
    info.flags = CURSOR_SUPPRESSED;
    sample();
    require(states.back()["hidden_reason"] == 2, "touch suppression");

    info.flags = CURSOR_SHOWING;
    info.hCursor = LoadCursorW(nullptr, IDC_HAND);
    pointer.publish(info, [&](auto channel, auto bytes) {
        return channel != "cursor_image" && send(channel, bytes);
    });
    require(states.back()["shape"] == 3 && !states.back().contains("image_id"), "semantic fallback");
    info.ptScreenPos.x = 1;
    sample();
    require(images.size() == 3 && states.back()["image_id"] == images.back()["image_id"], "retry");

    // Distinct custom HCURSOR handles with identical bitmaps must reuse the cached image_id.
    HCURSOR cloned_a = reinterpret_cast<HCURSOR>(CopyIcon(LoadCursorW(nullptr, IDC_ARROW)));
    HCURSOR cloned_b = reinterpret_cast<HCURSOR>(CopyIcon(LoadCursorW(nullptr, IDC_ARROW)));
    require(cloned_a != nullptr && cloned_b != nullptr && cloned_a != cloned_b, "clone cursors");
    info.hCursor = cloned_a;
    sample();
    const size_t images_after_first_clone = images.size();
    const auto first_clone_id = states.back().at("image_id");
    info.hCursor = cloned_b;
    sample();
    DestroyCursor(cloned_a);
    DestroyCursor(cloned_b);
    require(images.size() == images_after_first_clone &&
            states.back()["image_id"] == first_clone_id,
            "content-hash deduplication across distinct HCURSOR handles");

    // Video-embedded fallback emits render_mode=2 so the tablet hides its software/hardware pointer.
    pointer.set_embedded_in_video(true);
    sample();
    require(states.back()["render_mode"] == 2 && !states.back()["visible"] &&
            !states.back().at("position_update"),
            "embedded-in-video hides remote pointer");
    pointer.set_embedded_in_video(false);
    sample();
    require(states.back()["render_mode"] == 1 && states.back()["visible"],
            "restores remote pointer after leaving embedded cursor mode");
}
} // namespace

int main() {
    try {
        test();
        std::cout << "PASS: cursor PNG, hotspot, cache, visibility and feedback\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
