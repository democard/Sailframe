#pragma once
#include "window.h"
#include <objidl.h>
#include <gdiplus.h>

namespace sailframe::ui {
// Layout in 96-DPI units: full-bleed Harbor scene with right floating glass card.
constexpr int width = 920, height = 560;
constexpr int card_x = 492, card_y = 54, card_w = 388, card_h = 452;
constexpr int left = card_x + 30, form_width = card_w - 60;

enum Control { copy_id = 1, reveal, primary, decline, clear_trust, server_select };
enum class Feedback { none, copied, failed, trust_cleared, trust_failed };
struct Panel {
    View view;
    bool visible = false;
    Feedback feedback = Feedback::none;
    int active_seconds = -1;
    void paint_glass(Gdiplus::Graphics&) const;
    void paint(Gdiplus::Graphics&) const;
    void button(Gdiplus::Graphics&, Control, bool hover, bool pressed, bool focus) const;
    RECT bounds(Control) const;
    const wchar_t* caption(Control) const;
};
std::wstring format_elapsed(int seconds);
} // namespace sailframe::ui
