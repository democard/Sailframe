#pragma once
#include <minirtc.h>

namespace sailframe {
inline constexpr char display_stream[] = "Display1";
inline constexpr char audio_stream[] = "control_audio";
inline constexpr char control_stream[] = "control_data";
inline constexpr char mouse_move_stream[] = "mouse_move";
inline constexpr char file_stream[] = "file";
inline constexpr char file_feedback_stream[] = "file_feedback";

// The Android viewer subscribes by name. No clipboard sources.
inline bool register_streams(MiniRtcPeerPtr* peer) {
    return MiniRtcAddVideoStream(peer, display_stream) == 0 &&
           MiniRtcAddAudioStreamWithContentType(peer, audio_stream,
                                                MiniRtcAudioContentType::SystemAudio) == 0 &&
           MiniRtcAddDataStream(peer, "mouse", true) == 0 &&
           MiniRtcAddDataStream(peer, mouse_move_stream, false) == 0 &&
           MiniRtcAddDataStream(peer, "cursor_image", true) == 0 &&
           MiniRtcAddDataStream(peer, "keyboard", true) == 0 &&
           MiniRtcAddDataStream(peer, control_stream, true) == 0 &&
           MiniRtcAddDataStream(peer, file_stream, true) == 0 &&
           MiniRtcAddDataStream(peer, file_feedback_stream, true) == 0;
}
} // namespace sailframe
