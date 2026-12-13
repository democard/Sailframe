package dev.sailframe.remote.input;

import static android.view.KeyEvent.*;
import static org.junit.Assert.*;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import androidx.test.platform.app.InstrumentationRegistry;

import java.util.ArrayList;
import java.util.Arrays;
import org.junit.Test;

public final class KeyboardTest {
    private static void ui(Runnable r) {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(r);
    }

    private static KeyEvent event(int device, int action, int key, int scan, int meta, int ms) {
        return new KeyEvent(1000, 1000 + ms, action, key, 0, meta, device, scan, 0,
                InputDevice.SOURCE_KEYBOARD);
    }

    private static final class Keys implements Controls.Sink {
        boolean eligible = true;
        final Keyboard input = new Keyboard(this, () -> eligible);
        final ArrayList<Integer> edges = new ArrayList<>();
        @Override public void key(int vk, boolean down) { edges.add(down ? vk : -vk); }
        @Override public void pointer(float x, float y, int flag, int wheel) { fail("Unexpected pointer"); }

        void down(int key) { assertTrue(input.handle(event(5, ACTION_DOWN, key, 0, 0, 0))); }
        void up(int key) { assertTrue(input.handle(event(5, ACTION_UP, key, 0, 0, 120))); }
        void ctrlPlus(int key, int ms) {
            down(KEYCODE_CTRL_LEFT);
            assertTrue(input.handle(event(5, ACTION_DOWN, key, 0, META_CTRL_ON, ms)));
            up(key);
            up(KEYCODE_CTRL_LEFT);
        }

        void expect(Integer... expected) {
            assertEquals(Arrays.asList(expected), edges);
            edges.clear();
        }
    }

    @Test public void functionRowRequiresMatchingScanAndOption() {
        int[][] row = {
                {KEYCODE_HOME, 172, 0x1B}, {KEYCODE_SEARCH, 217, 0x70},
                {KEYCODE_MEDIA_PREVIOUS, 165, 0x75}, {KEYCODE_MEDIA_PLAY_PAUSE, 164, 0x76},
                {KEYCODE_MEDIA_NEXT, 163, 0x77}, {KEYCODE_VOLUME_DOWN, 114, 0x78},
                {KEYCODE_VOLUME_UP, 115, 0x79}, {KEYCODE_BRIGHTNESS_DOWN, 224, 0x7A},
                {KEYCODE_BRIGHTNESS_UP, 225, 0x7B}
        };
        for (int[] test : row) {
            KeyEvent action = event(5, ACTION_DOWN, test[0], test[1], 0, 0);
            assertEquals(test[2], WinKeys.plain(action, true, false));
            assertEquals(0, WinKeys.plain(action, false, false));
            assertEquals(0, WinKeys.plain(event(5, ACTION_DOWN, test[0], 0, 0, 0), true, false));
        }
        // Ordinary PC function keys work even when the tablet row is disabled.
        for (int i = 0; i < 12; i++) {
            int scan = i < 10 ? 59 + i : 87 + i - 10;
            for (int code : new int[]{KEYCODE_F1 + i, KEYCODE_UNKNOWN}) {
                assertEquals(0x70 + i, WinKeys.plain(event(5, ACTION_DOWN, code, scan, 0, 0), false, false));
            }
        }
    }

    @Test public void escapeAliasesAndRightAlt() {
        ui(() -> {
            var k = new Keys();
            for (int key : new int[]{KEYCODE_ESCAPE, KEYCODE_BACK, KEYCODE_UNKNOWN}) {
                assertTrue(k.input.handle(event(5, ACTION_DOWN, key, 1, 0, 0)));
                assertTrue(k.input.handle(event(5, ACTION_UP, key, 1, 0, 5)));
                k.expect(27, -27);
            }
            k.down(KEYCODE_ALT_RIGHT);
            k.input.options(true, true);
            k.expect(18, -18);
            k.down(KEYCODE_ALT_RIGHT);
            k.up(KEYCODE_ALT_RIGHT);
            k.expect(27, -27);
        });
    }

    @Test public void tabletChordsEndAt100msAndCanBeDisabled() {
        ui(() -> {
            var k = new Keys();
            int fn = 0x71;
            for (int key : new int[]{KEYCODE_A, KEYCODE_C, KEYCODE_V, KEYCODE_X}) {
                k.ctrlPlus(key, 100);
                k.expect(fn, -fn);
                fn++;
            }
            k.ctrlPlus(KEYCODE_C, 101);
            k.expect(17, 67, -67, -17);
            k.ctrlPlus(KEYCODE_Z, 30);
            k.expect(17, 90, -90, -17);
            k.input.options(false, false);
            k.ctrlPlus(KEYCODE_A, 10);
            k.expect(17, 65, -65, -17);
        });
    }

    @Test public void shiftingOrSwitchingDeviceDoesNotTurnCopyIntoF3() {
        ui(() -> {
            var k = new Keys();
            k.down(KEYCODE_SHIFT_LEFT);
            k.ctrlPlus(KEYCODE_C, 20);
            k.up(KEYCODE_SHIFT_LEFT);
            k.expect(16, 17, 67, -67, -17, -16);
            k.down(KEYCODE_CTRL_LEFT);
            assertTrue(k.input.handle(event(7, ACTION_DOWN, KEYCODE_C, 0, META_CTRL_ON, 1)));
            k.input.removeDevice(7);
            k.up(KEYCODE_CTRL_LEFT);
            k.expect(17, 67, -67, -17);
        });
    }

    @Test public void heldCtrlFiresOnceUnlessFocusLostOrUnplugged() {
        var live = new Keys();
        var lost = new Keys();
        var gone = new Keys();
        ui(() -> {
            live.down(KEYCODE_CTRL_LEFT);
            live.up(KEYCODE_CTRL_LEFT);
            live.expect(17, -17);
            for (var k : new Keys[]{live, lost, gone}) {
                k.down(KEYCODE_CTRL_LEFT);
                k.expect();
            }
            lost.eligible = false;
            gone.input.removeDevice(5);
        });
        SystemClock.sleep(160);
        ui(() -> {
            live.expect(17);
            live.up(KEYCODE_CTRL_LEFT);
            live.expect(-17);
            lost.input.release();
            gone.input.release();
            lost.expect();
            gone.expect();
        });
    }

    @Test public void releaseUnwindsScreenClipAndSharedModifiersOnlyOnce() {
        ui(() -> {
            var k = new Keys();
            k.down(KEYCODE_META_LEFT);
            k.down(KEYCODE_SHIFT_LEFT);
            k.down(KEYCODE_SHIFT_RIGHT);
            k.up(KEYCODE_SHIFT_LEFT);
            k.down(KEYCODE_S);
            k.input.release();
            k.input.release();
            k.expect(91, 16, 83, -83, -16, -91);
        });
    }

    @Test public void noFocusedSessionNeverCaptures() {
        ui(() -> {
            var sink = new Keys();
            var controls = new Controls(sink);
            KeyEvent esc = event(5, ACTION_DOWN, KEYCODE_ESCAPE, 1, 0, 0);
            assertFalse(controls.dispatch(esc));
            controls.active(true);
            assertFalse(controls.filtered(esc));
            controls.close();
            controls.active(true);
            assertFalse(controls.dispatch(esc));
            sink.expect();
        });
    }
}
