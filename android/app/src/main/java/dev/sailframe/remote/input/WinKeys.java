package dev.sailframe.remote.input;

import static android.view.KeyEvent.*;

import android.os.Build;
import android.view.KeyEvent;

/** Maps only hardware keyboard events that have passed the foreground gate. */
final class WinKeys {
    static final int CTRL = 0x11;
    private static final int ESC = 0x1B, F1 = 0x70;

    private WinKeys() {}

    static int plain(KeyEvent event, boolean fnRow, boolean altEscape) {
        int key = event.getKeyCode();
        int scan = event.getScanCode();

        if (key >= KEYCODE_A && key <= KEYCODE_Z) return 'A' + key - KEYCODE_A;
        if (key >= KEYCODE_0 && key <= KEYCODE_9) return '0' + key - KEYCODE_0;
        if (key >= KEYCODE_NUMPAD_0 && key <= KEYCODE_NUMPAD_9)
            return 0x60 + key - KEYCODE_NUMPAD_0;
        if (key >= KEYCODE_F1 && key <= KEYCODE_F12) return F1 + key - KEYCODE_F1;

        if (key == KEYCODE_UNKNOWN) {
            if (scan == 1) return ESC;
            if (scan >= 59 && scan <= 68) return F1 + scan - 59;
            if (scan == 87 || scan == 88) return F1 + 10 + scan - 87;
            return 0;
        }
        if (fnRow) {
            int mapped = hotkey(key, scan);
            if (mapped != 0) return mapped;
        }
        return switch (key) {
            case KEYCODE_META_LEFT, KEYCODE_META_RIGHT -> 0x5B;
            case KEYCODE_SHIFT_LEFT, KEYCODE_SHIFT_RIGHT -> 0x10;
            case KEYCODE_CTRL_LEFT, KEYCODE_CTRL_RIGHT -> CTRL;
            case KEYCODE_ALT_LEFT -> 0x12;
            case KEYCODE_ALT_RIGHT -> altEscape ? ESC : 0x12;
            case KEYCODE_ESCAPE -> ESC;
            // Some keyboards alias Esc to Back. Do not swallow an ordinary Back button.
            case KEYCODE_BACK -> scan == 1 || scan == 0 ||
                    (scan == 158 && "CHG-W60".equals(Build.MODEL)) ? ESC : 0;
            case KEYCODE_DEL -> 0x08;
            case KEYCODE_TAB -> 0x09;
            case KEYCODE_ENTER, KEYCODE_NUMPAD_ENTER -> 0x0D;
            case KEYCODE_BREAK -> 0x13;
            case KEYCODE_CAPS_LOCK -> 0x14;
            case KEYCODE_SPACE -> 0x20;
            case KEYCODE_PAGE_UP -> 0x21;
            case KEYCODE_PAGE_DOWN -> 0x22;
            case KEYCODE_MOVE_END -> 0x23;
            case KEYCODE_MOVE_HOME -> 0x24;
            case KEYCODE_DPAD_LEFT -> 0x25;
            case KEYCODE_DPAD_UP -> 0x26;
            case KEYCODE_DPAD_RIGHT -> 0x27;
            case KEYCODE_DPAD_DOWN -> 0x28;
            case KEYCODE_SYSRQ -> 0x2C;
            case KEYCODE_INSERT -> 0x2D;
            case KEYCODE_FORWARD_DEL -> 0x2E;
            case KEYCODE_NUMPAD_MULTIPLY -> 0x6A;
            case KEYCODE_NUMPAD_ADD -> 0x6B;
            case KEYCODE_NUMPAD_COMMA -> 0x6C;
            case KEYCODE_NUMPAD_SUBTRACT -> 0x6D;
            case KEYCODE_NUMPAD_DOT -> 0x6E;
            case KEYCODE_NUMPAD_DIVIDE -> 0x6F;
            case KEYCODE_NUM_LOCK -> 0x90;
            case KEYCODE_SCROLL_LOCK -> 0x91;
            case KEYCODE_SEMICOLON -> 0xBA;
            case KEYCODE_EQUALS, KEYCODE_NUMPAD_EQUALS -> 0xBB;
            case KEYCODE_COMMA -> 0xBC;
            case KEYCODE_MINUS -> 0xBD;
            case KEYCODE_PERIOD -> 0xBE;
            case KEYCODE_SLASH -> 0xBF;
            case KEYCODE_GRAVE -> 0xC0;
            case KEYCODE_LEFT_BRACKET -> 0xDB;
            case KEYCODE_BACKSLASH -> 0xDC;
            case KEYCODE_RIGHT_BRACKET -> 0xDD;
            case KEYCODE_APOSTROPHE -> 0xDE;
            default -> 0;
        };
    }

    // Require both parts: an Android action alone could be a local system key.
    private static int hotkey(int key, int scan) {
        return switch (scan) {
            case 172 -> key == KEYCODE_HOME ? ESC : 0;
            case 217 -> key == KEYCODE_SEARCH ? F1 : 0;
            case 165 -> key == KEYCODE_MEDIA_PREVIOUS ? F1 + 5 : 0;
            case 164 -> key == KEYCODE_MEDIA_PLAY_PAUSE ? F1 + 6 : 0;
            case 163 -> key == KEYCODE_MEDIA_NEXT ? F1 + 7 : 0;
            case 114 -> key == KEYCODE_VOLUME_DOWN ? F1 + 8 : 0;
            case 115 -> key == KEYCODE_VOLUME_UP ? F1 + 9 : 0;
            case 224 -> key == KEYCODE_BRIGHTNESS_DOWN ? F1 + 10 : 0;
            case 225 -> key == KEYCODE_BRIGHTNESS_UP ? F1 + 11 : 0;
            default -> 0;
        };
    }

    static boolean ctrlAlone(KeyEvent event) {
        return !event.isMetaPressed() && !event.isAltPressed() && !event.isShiftPressed();
    }

    static int functionChord(KeyEvent event) {
        if (!event.isCtrlPressed() || !ctrlAlone(event)) return 0;
        return switch (event.getKeyCode()) {
            case KEYCODE_A -> F1 + 1;
            case KEYCODE_C -> F1 + 2;
            case KEYCODE_V -> F1 + 3;
            case KEYCODE_X -> F1 + 4;
            default -> 0;
        };
    }

    static boolean modifier(int vk) {
        return vk == 0x10 || vk == CTRL || vk == 0x12 || vk == 0x5B;
    }

    static boolean repeatable(int vk) {
        return !modifier(vk) && vk != 0x14 && vk != 0x90 && vk != 0x91 &&
                vk != 0x2C && vk != 0x13 && vk != 0x2D;
    }
}
