#include "pointer.h"
#include "image.h"
#include <nlohmann/json.hpp>
#include <algorithm>

namespace sailframe {
namespace {
enum Reason { visible = 0, hidden = 1, suppressed = 2, no_mouse = 3 };

int visibility(const CURSORINFO& info, const RECT& bounds) {
    if (!PtInRect(&bounds, info.ptScreenPos)) return hidden;
    if (info.flags & CURSOR_SUPPRESSED) return suppressed;
    if (info.flags & CURSOR_SHOWING) return visible;
    if (!GetSystemMetrics(SM_MOUSEPRESENT) && !GetSystemMetrics(SM_REMOTESESSION))
        return no_mouse;
    return hidden;
}

int shape(HCURSOR cursor) {
    // Fallbacks understood by the tablet when a bitmap is unavailable.
    static const struct { LPCWSTR resource; int value; } roles[] = {
        {IDC_ARROW, 0}, {IDC_HELP, 2}, {IDC_HAND, 3}, {IDC_APPSTARTING, 4},
        {IDC_WAIT, 5}, {IDC_CROSS, 6}, {IDC_IBEAM, 7}, {IDC_SIZEALL, 10},
        {IDC_NO, 12}, {IDC_UPARROW, 17}, {IDC_SIZEWE, 25}, {IDC_SIZENS, 26},
        {IDC_SIZENESW, 27}, {IDC_SIZENWSE, 28}
    };
    for (auto role : roles)
        if (cursor == LoadCursorW(nullptr, role.resource)) return role.value;
    return 0;
}

double normalized(LONG value, LONG start, LONG end) {
    // DesktopView positions the hotspot over [0, size - 1].
    return double(value - start) / std::max(1L, end - start - 1);
}
} // namespace

Pointer::Icon Pointer::icon(HCURSOR handle, const Send& send) {
    for (const auto& entry : icons_)
        if (handle == entry.handle) return entry;

    Icon result{handle, shape(handle), std::to_string(next_id_++), 0};
    auto bitmap = cursor_bitmap(handle, result.id);
    result.content_hash = bitmap.content_hash;
    if (bitmap.content_hash != 0) {
        for (const auto& entry : icons_) {
            if (entry.content_hash == bitmap.content_hash && !entry.id.empty()) {
                Icon alias{handle, entry.shape, entry.id, entry.content_hash};
                if (icons_.size() == 32) icons_.pop_front();
                icons_.push_back(alias);
                return alias;
            }
        }
    }
    if (bitmap.payload.empty()) {
        result.id.clear();
    } else if (!send("cursor_image", bitmap.payload)) {
        // Never reference an image the transport rejected. Retry on the next update.
        result.id.clear();
        return result;
    }
    // Same FIFO policy as DesktopView, with room to spare in its 64-image cache.
    if (icons_.size() == 32) icons_.pop_front();
    icons_.push_back(result);
    return result;
}

void Pointer::set_embedded_in_video(bool embedded) {
    embedded_in_video_ = embedded;
}

void Pointer::remote_motion() {
    // Let Android track its own mouse even while the Windows shape changes.
    feedback_due_ = GetTickCount64() + 300;
    position_pending_ = true;
}

void Pointer::poll(const Send& send) {
    CURSORINFO info{sizeof(CURSORINFO)};
    if (GetCursorInfo(&info)) publish(info, send);
}

void Pointer::publish(const CURSORINFO& info, const Send& send) {
    const auto now = GetTickCount64();
    const int reason = visibility(info, bounds_);
    const bool show = reason == visible;
    HCURSOR cursor = show ? info.hCursor : nullptr;
    if (show && !cursor) return; // Incomplete sample during a shape change.

    // A brief hide/show around an application redraw must not blink on the tablet.
    if (reason == hidden && last_reason_ == visible) {
        if (!hide_due_) hide_due_ = now + 50;
        if (now < hide_due_) return;
    } else {
        hide_due_ = 0;
    }

    const POINT p = info.ptScreenPos;
    const bool embedded = show && embedded_in_video_;
    const bool position = show && !embedded && now >= feedback_due_;
    const bool moved = position && (position_pending_ || p.x != last_point_.x || p.y != last_point_.y);
    if (!moved && last_cursor_ == cursor && reason == last_reason_ &&
        embedded == last_embedded_ && now - sent_at_ < 500)
        return;

    const auto sprite = show ? icon(cursor, send) : Icon{nullptr, 1, {}, 0};
    const int render_mode = !show ? 3 : (embedded ? 2 : 1);
    nlohmann::json state{
        {"seq", ++sequence_}, {"visible", show && !embedded}, {"shape", sprite.shape},
        {"render_mode", render_mode}, {"hidden_reason", reason},
        {"position_update", position}, {"position_valid", position}
    };
    if (position) {
        state["display_id"] = 0;
        state["x"] = normalized(p.x, bounds_.left, bounds_.right);
        state["y"] = normalized(p.y, bounds_.top, bounds_.bottom);
    }
    if (!sprite.id.empty()) state["image_id"] = sprite.id;
    const nlohmann::json packet{{"type", 8}, {"cursor_state", std::move(state)}};
    if (!send("mouse", packet.dump())) return;

    sent_at_ = now;
    last_cursor_ = cursor;
    last_reason_ = reason;
    last_embedded_ = embedded;
    if (position) {
        last_point_ = p;
        position_pending_ = false;
    }
}
} // namespace sailframe
