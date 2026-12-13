#pragma once
#include <minirtc.h>

namespace sailframe {
inline constexpr char display_stream[] = "Display1";
inline constexpr char control_stream[] = "control_data";

// The Android viewer subscribes by name. No clipboard, file or audio sources.
inline bool register_streams(MiniRtcPeerPtr* peer) {
    return MiniRtcAddVideoStream(peer, display_stream) == 0 &&
           MiniRtcAddDataStream(peer, "mouse", true) == 0 &&
           MiniRtcAddDataStream(peer, "cursor_image", true) == 0 &&
           MiniRtcAddDataStream(peer, "keyboard", true) == 0 &&
           MiniRtcAddDataStream(peer, control_stream, true) == 0;
}
} // namespace sailframe
