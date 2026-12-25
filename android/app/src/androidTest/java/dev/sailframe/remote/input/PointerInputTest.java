package dev.sailframe.remote.input;

import static org.junit.Assert.*;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import androidx.test.platform.app.InstrumentationRegistry;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import org.junit.Test;

public final class PointerInputTest {
    private static void ui(Runnable action) {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(action);
    }

    private static final class Pad implements Controls.Sink {
        final PointerInput input = new PointerInput(this);
        final View view;
        final ArrayList<Integer> edges = new ArrayList<>();
        final ArrayList<JSONArray> frames = new ArrayList<>();
        float x, y;
        int vertical;

        Pad() {
            view = new View(InstrumentationRegistry.getInstrumentation().getTargetContext());
            view.layout(0, 0, 1000, 500);
        }
        @Override public void key(int vk, boolean down) { fail("Unexpected key"); }
        @Override public void pointer(float x, float y, int flag, int wheel) {
            this.x = x;
            this.y = y;
            edges.add(flag);
            if (flag == 7) vertical += wheel;
        }

        @Override public void touch(TouchFrame frame) {
            try {
                JSONObject root = new JSONObject(new String(frame.bytes, StandardCharsets.UTF_8));
                assertEquals(17, root.getInt("type"));
                assertEquals(0, root.getInt("display"));
                frames.add(root.getJSONArray("contacts"));
            } catch (JSONException e) {
                throw new AssertionError(e);
            }
        }

        void contact(int frame, int index, int id, int phase, float x, float y) {
            JSONArray p = frames.get(frame).optJSONArray(index);
            assertNotNull(p);
            assertEquals(4, p.length());
            assertEquals(id, p.optInt(0, -1));
            assertEquals(phase, p.optInt(1, -1));
            assertEquals(x, p.optDouble(2), .0001);
            assertEquals(y, p.optDouble(3), .0001);
        }

        void finger(int action, float x, float y, int... ids) {
            emit(action, x, y, 0, InputDevice.SOURCE_TOUCHSCREEN, 0, ids.length == 0 ? new int[] {0} : ids);
        }
        void pair(int action, float x, float y) {
            if (action != MotionEvent.ACTION_MOVE) action |= 1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT;
            finger(action, x, y, 0, 1);
        }
        void mouse(int action, int buttons) {
            emit(action, 250, 125, buttons, InputDevice.SOURCE_MOUSE, 0, 0);
        }
        void right(int action, int repeat) {
            long now = SystemClock.uptimeMillis();
            assertTrue(input.rightButton(new KeyEvent(now, now, action, KeyEvent.KEYCODE_BACK,
                    repeat, 0, 1, 0x111, 0, InputDevice.SOURCE_MOUSE)));
        }
        void emit(int action, float x, float y, int buttons, int source, float wheel, int... ids) {
            int count = ids.length;
            var props = new MotionEvent.PointerProperties[count];
            var points = new MotionEvent.PointerCoords[count];
            for (int i = 0; i < count; i++) {
                props[i] = new MotionEvent.PointerProperties();
                props[i].id = ids[i];
                props[i].toolType = source == InputDevice.SOURCE_MOUSE
                        ? MotionEvent.TOOL_TYPE_MOUSE : MotionEvent.TOOL_TYPE_FINGER;
                points[i] = new MotionEvent.PointerCoords();
                points[i].x = x + 100 * i;
                points[i].y = y;
                points[i].setAxisValue(MotionEvent.AXIS_VSCROLL, wheel);
            }
            long now = SystemClock.uptimeMillis();
            MotionEvent e = MotionEvent.obtain(now, now, action, count, props, points, 0, buttons,
                    1f, 1f, source == InputDevice.SOURCE_TOUCHSCREEN ? 1 : 999999, 0, source, 0);
            try { assertTrue(input.handle(view, e)); } finally { e.recycle(); }
        }
    }

    @Test public void nativeTouchSendsDownImmediatelyAndClampsDragToVideo() {
        ui(() -> {
            var pad = new Pad();
            pad.input.nativeTouch(true);
            pad.finger(MotionEvent.ACTION_DOWN, 250, 375);
            pad.contact(0, 0, 0, 0, .25f, .75f);
            pad.input.nativeTouch(true);
            pad.finger(MotionEvent.ACTION_MOVE, 1050, -5);
            pad.contact(1, 0, 0, 1, 1, 0);
            pad.finger(MotionEvent.ACTION_UP, 950, 50);
            pad.contact(2, 0, 0, 2, .95f, .1f);
            pad.input.reset();
            assertEquals(3, pad.frames.size());
            assertTrue(pad.edges.isEmpty());
        });
    }

    @Test public void nativeTouchUsesStableIdsAndOnlyChangesTheActingFinger() {
        ui(() -> {
            var pad = new Pad();
            pad.input.nativeTouch(true);
            pad.finger(MotionEvent.ACTION_DOWN, 300, 100, 7);
            pad.finger(MotionEvent.ACTION_POINTER_DOWN, 200, 100, 31, 7);
            assertEquals(1, pad.frames.get(1).length());
            pad.contact(1, 0, 31, 0, .2f, .2f);
            pad.finger(MotionEvent.ACTION_MOVE, 250, 150, 7, 31);
            assertEquals(2, pad.frames.get(2).length());
            pad.contact(2, 0, 7, 1, .25f, .3f);
            pad.contact(2, 1, 31, 1, .35f, .3f);
            pad.finger(MotionEvent.ACTION_POINTER_UP, 250, 150, 7, 31);
            assertEquals(1, pad.frames.get(3).length());
            pad.contact(3, 0, 7, 2, .25f, .3f);
            pad.finger(MotionEvent.ACTION_UP, 350, 150, 31);
            pad.contact(4, 0, 31, 2, .35f, .3f);
            assertEquals(5, pad.frames.size());
            assertTrue(pad.edges.isEmpty());
        });
    }

    @Test public void unsupportedTouchNeverTurnsIntoMouseInput() {
        ui(() -> {
            var pad = new Pad();
            pad.finger(MotionEvent.ACTION_DOWN, 250, 100);
            pad.finger(MotionEvent.ACTION_UP, 250, 100);
            pad.finger(MotionEvent.ACTION_DOWN, 250, 100);
            pad.finger(MotionEvent.ACTION_MOVE, 500, 250);
            pad.pair(MotionEvent.ACTION_POINTER_DOWN, 500, 250);
            pad.pair(MotionEvent.ACTION_MOVE, 100, 100);
            pad.pair(MotionEvent.ACTION_POINTER_UP, 100, 100);
            pad.finger(MotionEvent.ACTION_UP, 100, 100);
            assertTrue(pad.edges.isEmpty());
            assertTrue(pad.frames.isEmpty());
            pad.mouse(MotionEvent.ACTION_HOVER_ENTER, 0);
            pad.mouse(MotionEvent.ACTION_HOVER_MOVE, 0);
            pad.mouse(MotionEvent.ACTION_DOWN, MotionEvent.BUTTON_PRIMARY);
            pad.mouse(MotionEvent.ACTION_UP, 0);
            assertEquals(Arrays.asList(0, 1, 2), pad.edges);
        });
    }

    @Test public void touchCancelLeavesMouseDragAndWheelActive() {
        ui(() -> {
            var pad = new Pad();
            pad.input.nativeTouch(true);
            pad.finger(MotionEvent.ACTION_DOWN, 700, 100);
            pad.mouse(MotionEvent.ACTION_DOWN, MotionEvent.BUTTON_PRIMARY);
            pad.finger(MotionEvent.ACTION_MOVE, 750, 200);
            pad.mouse(MotionEvent.ACTION_MOVE, MotionEvent.BUTTON_PRIMARY);
            pad.emit(MotionEvent.ACTION_SCROLL, 250, 125, MotionEvent.BUTTON_PRIMARY,
                    InputDevice.SOURCE_MOUSE, 1, 0);
            pad.finger(MotionEvent.ACTION_CANCEL, 750, 200);
            pad.contact(1, 0, 0, 1, .75f, .4f);
            assertEquals(0, pad.frames.get(2).length());
            assertEquals(Arrays.asList(1, 0, 7), pad.edges);
            pad.mouse(MotionEvent.ACTION_MOVE, MotionEvent.BUTTON_PRIMARY);
            pad.mouse(MotionEvent.ACTION_UP, 0);
            assertEquals(Arrays.asList(1, 0, 7, 0, 2), pad.edges);
            assertEquals(.25f, pad.x, .001f);
            assertEquals(.25f, pad.y, .001f);
        });
    }

    @Test public void mouseCancelLeavesFingerDragActive() {
        ui(() -> {
            var pad = new Pad();
            pad.input.nativeTouch(true);
            pad.mouse(MotionEvent.ACTION_DOWN, MotionEvent.BUTTON_PRIMARY);
            pad.finger(MotionEvent.ACTION_DOWN, 300, 100);
            pad.mouse(MotionEvent.ACTION_CANCEL, 0);
            pad.finger(MotionEvent.ACTION_MOVE, 400, 200);
            pad.finger(MotionEvent.ACTION_UP, 450, 250);
            assertEquals(Arrays.asList(1, 2), pad.edges);
            pad.contact(0, 0, 0, 0, .3f, .2f);
            pad.contact(1, 0, 0, 1, .4f, .4f);
            pad.contact(2, 0, 0, 2, .45f, .5f);
            assertEquals(3, pad.frames.size());
        });
    }

    @Test public void capabilityChangesCancelOnlyTouchAndKeepHardwareTouchpad() {
        ui(() -> {
            var pad = new Pad();
            pad.emit(MotionEvent.ACTION_DOWN, 200, 100, 0, InputDevice.SOURCE_TOUCHPAD, 0, 0);
            pad.input.nativeTouch(true);
            pad.finger(MotionEvent.ACTION_DOWN, 700, 100);
            pad.emit(MotionEvent.ACTION_UP, 200, 100, 0, InputDevice.SOURCE_TOUCHPAD, 0, 0);
            assertEquals(Arrays.asList(1, 2), pad.edges);
            pad.right(KeyEvent.ACTION_DOWN, 0);
            pad.input.nativeTouch(false);
            pad.finger(MotionEvent.ACTION_UP, 700, 100);
            assertEquals(2, pad.frames.size());
            assertEquals(0, pad.frames.get(1).length());
            assertEquals(Arrays.asList(1, 2, 3), pad.edges);
            pad.right(KeyEvent.ACTION_UP, 0);
            assertEquals(Arrays.asList(1, 2, 3, 4), pad.edges);
            assertEquals(.2f, pad.x, .001f);
            assertEquals(.2f, pad.y, .001f);
        });
    }

    @Test public void resetReleasesAllInputsOnceAndRejectsLateContacts() {
        ui(() -> {
            var pad = new Pad();
            pad.input.nativeTouch(true);
            pad.finger(MotionEvent.ACTION_DOWN, 250, 100);
            pad.pair(MotionEvent.ACTION_POINTER_DOWN, 250, 100);
            pad.mouse(MotionEvent.ACTION_DOWN, MotionEvent.BUTTON_PRIMARY);
            pad.input.reset();
            pad.input.reset();
            pad.pair(MotionEvent.ACTION_POINTER_DOWN, 250, 100);
            pad.finger(MotionEvent.ACTION_UP, 250, 100);
            pad.mouse(MotionEvent.ACTION_UP, 0);
            assertEquals(0, pad.frames.get(2).length());
            assertEquals(3, pad.frames.size());
            assertEquals(Arrays.asList(1, 2), pad.edges);
        });
    }

    @Test public void hoverAndButtonlessMouseSynthesizeClicksWithoutInjectingContacts() {
        ui(() -> {
            var pad = new Pad();
            pad.input.nativeTouch(true);
            pad.mouse(MotionEvent.ACTION_HOVER_ENTER, 0);
            pad.mouse(MotionEvent.ACTION_HOVER_MOVE, 0);
            pad.mouse(MotionEvent.ACTION_MOVE, 0);
            pad.mouse(MotionEvent.ACTION_DOWN, 0);
            pad.mouse(MotionEvent.ACTION_UP, 0);
            pad.mouse(MotionEvent.ACTION_DOWN, 0);
            pad.emit(MotionEvent.ACTION_MOVE, 800, 400, 0, InputDevice.SOURCE_MOUSE, 0, 0);
            pad.mouse(MotionEvent.ACTION_UP, 0);
            assertEquals(Arrays.asList(0, 0, 1, 2, 1, 0, 2), pad.edges);
            assertTrue(pad.frames.isEmpty());
        });
    }

    @Test public void hardwareTouchpadStillTapsAndDragsWithoutButtons() {
        ui(() -> {
            var pad = new Pad();
            pad.input.nativeTouch(true);
            int source = InputDevice.SOURCE_TOUCHPAD;
            pad.emit(MotionEvent.ACTION_DOWN, 250, 100, 0, source, 0, 0);
            pad.emit(MotionEvent.ACTION_UP, 250, 100, 0, source, 0, 0);
            pad.emit(MotionEvent.ACTION_DOWN, 250, 100, 0, source, 0, 0);
            pad.emit(MotionEvent.ACTION_MOVE, 800, 400, 0, source, 0, 0);
            pad.emit(MotionEvent.ACTION_UP, 800, 400, 0, source, 0, 0);
            assertEquals(Arrays.asList(1, 2, 1, 0, 2), pad.edges);
            assertTrue(pad.frames.isEmpty());
        });
    }

    @Test public void mouseBackUsesCenterThenLatestPositionAndReleasesOnceOnReset() {
        ui(() -> {
            var pad = new Pad();
            pad.right(KeyEvent.ACTION_DOWN, 0);
            assertEquals(.5f, pad.x, .001f);
            assertEquals(.5f, pad.y, .001f);
            pad.right(KeyEvent.ACTION_DOWN, 1);
            pad.right(KeyEvent.ACTION_UP, 0);
            pad.mouse(MotionEvent.ACTION_HOVER_MOVE, 0);
            pad.right(KeyEvent.ACTION_DOWN, 0);
            assertEquals(.25f, pad.x, .001f);
            assertEquals(.25f, pad.y, .001f);
            pad.input.reset();
            pad.right(KeyEvent.ACTION_DOWN, 1);
            pad.right(KeyEvent.ACTION_UP, 0);
            assertEquals(Arrays.asList(3, 4, 0, 3, 4), pad.edges);
        });
    }

    @Test public void mouseAndBackShareOneRightButtonAcrossBothReleaseOrders() {
        ui(() -> {
            var pad = new Pad();
            pad.right(KeyEvent.ACTION_DOWN, 0);
            pad.mouse(MotionEvent.ACTION_DOWN, MotionEvent.BUTTON_SECONDARY);
            pad.right(KeyEvent.ACTION_UP, 0);
            assertEquals(Arrays.asList(3), pad.edges);
            pad.mouse(MotionEvent.ACTION_UP, 0);
            pad.mouse(MotionEvent.ACTION_DOWN, 0);
            pad.right(KeyEvent.ACTION_DOWN, 0);
            pad.mouse(MotionEvent.ACTION_BUTTON_PRESS, MotionEvent.BUTTON_SECONDARY);
            pad.mouse(MotionEvent.ACTION_BUTTON_RELEASE, 0);
            pad.mouse(MotionEvent.ACTION_UP, 0);
            assertEquals(Arrays.asList(3, 4, 3), pad.edges);
            pad.right(KeyEvent.ACTION_UP, 0);
            pad.mouse(MotionEvent.ACTION_DOWN, 0);
            pad.right(KeyEvent.ACTION_DOWN, 0);
            pad.right(KeyEvent.ACTION_UP, 0);
            pad.mouse(MotionEvent.ACTION_UP, 0);
            assertEquals(Arrays.asList(3, 4, 3, 4, 3, 4), pad.edges);
        });
    }

    @Test public void reversingWheelDoesNotLoseFirstNotchToOldFraction() {
        ui(() -> {
            var pad = new Pad();
            for (float step : new float[] {.75f, -1f, -.25f, .5f, .5f}) {
                pad.emit(MotionEvent.ACTION_SCROLL, 100, 200, 0, InputDevice.SOURCE_MOUSE, step, 0);
            }
            assertEquals(Arrays.asList(7, 7), pad.edges);
            assertEquals(0, pad.vertical);
            assertTrue(pad.frames.isEmpty());
        });
    }

    @Test public void mouseButtonsDoNotDuplicateAndScrollRetainsFractions() {
        ui(() -> {
            var pad = new Pad();
            pad.mouse(MotionEvent.ACTION_HOVER_MOVE, 0);
            pad.mouse(MotionEvent.ACTION_DOWN, MotionEvent.BUTTON_PRIMARY);
            pad.mouse(MotionEvent.ACTION_BUTTON_PRESS, MotionEvent.BUTTON_PRIMARY);
            pad.mouse(MotionEvent.ACTION_MOVE, MotionEvent.BUTTON_PRIMARY);
            pad.mouse(MotionEvent.ACTION_BUTTON_RELEASE, 0);
            pad.mouse(MotionEvent.ACTION_UP, 0);
            pad.mouse(MotionEvent.ACTION_DOWN, 0);
            pad.mouse(MotionEvent.ACTION_BUTTON_PRESS, MotionEvent.BUTTON_SECONDARY);
            pad.mouse(MotionEvent.ACTION_UP, 0);
            pad.mouse(MotionEvent.ACTION_DOWN, MotionEvent.BUTTON_TERTIARY);
            pad.mouse(MotionEvent.ACTION_CANCEL, 0);
            for (int i = 0; i < 2; i++)
                pad.emit(MotionEvent.ACTION_SCROLL, 10, 10, 0, InputDevice.SOURCE_MOUSE, .5f, 0);
            assertEquals(Arrays.asList(0, 1, 0, 2, 3, 4, 5, 6, 7), pad.edges);
            assertEquals(1, pad.vertical);
        });
    }
}
