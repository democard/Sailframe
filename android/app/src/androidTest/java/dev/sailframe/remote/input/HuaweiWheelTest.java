package dev.sailframe.remote.input;

import static android.view.InputDevice.*;
import static android.view.MotionEvent.*;
import static org.junit.Assert.*;

import android.view.MotionEvent;
import android.view.View;
import androidx.test.platform.app.InstrumentationRegistry;
import java.util.ArrayList;
import java.util.Arrays;
import org.junit.Test;

public final class HuaweiWheelTest {
    private static void ui(Runnable check) {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(check);
    }

    private static final class Pad extends View implements Controls.Sink {
        final PointerInput input;
        final ArrayList<Integer> ticks = new ArrayList<>();
        final ArrayList<Boolean> contacts = new ArrayList<>();
        final float half;
        float x, y;
        long time = 1000;
        Runnable timeout;

        Pad(boolean vendor) {
            super(InstrumentationRegistry.getInstrumentation().getTargetContext());
            layout(0, 0, 1000, 1000);
            input = new PointerInput(this, vendor);
            input.nativeTouch(true);
            half = Math.round(64 * getResources().getDisplayMetrics().density) / 2f;
        }

        // Run the recognition deadline explicitly, without sleeping the instrumentation thread.
        @Override public boolean postDelayed(Runnable task, long delay) {
            timeout = task;
            return true;
        }

        @Override public boolean removeCallbacks(Runnable task) {
            if (task == timeout) timeout = null;
            return true;
        }

        @Override public void key(int vk, boolean down) { fail("Unexpected key"); }
        @Override public void touch(TouchFrame frame) { contacts.add(frame.contactsRemain); }
        @Override public void pointer(float x, float y, int flag, int wheel) {
            assertEquals(7, flag);
            this.x = x;
            this.y = y;
            ticks.add(wheel);
        }

        void stroke(int action, float... rows) {
            send(0, TOOL_TYPE_UNKNOWN, action, 500, rows);
        }

        void send(int device, int tool, int action, float column, float... rows) {
            PointerProperties p = new PointerProperties();
            p.id = 0;
            p.toolType = tool;
            PointerCoords point = new PointerCoords();
            point.x = column;
            point.y = rows[0];
            int source = tool == TOOL_TYPE_MOUSE ? SOURCE_MOUSE : SOURCE_TOUCHSCREEN;
            MotionEvent event = MotionEvent.obtain(1000, time += 5, action, 1,
                    new PointerProperties[]{p}, new PointerCoords[]{point}, 0, 0,
                    1, 1, device, 0, source, 0);
            try {
                for (int i = 1; i < rows.length; i++)
                    event.addBatch(time += 5, column, rows[i], 1, 1, 0);
                assertTrue(input.handle(this, event));
            } finally {
                event.recycle();
            }
        }
    }

    @Test public void batchedHalfStepsKeepHardwarePositionAndReverseCleanly() {
        ui(() -> {
            Pad p = new Pad(true);
            p.send(3, TOOL_TYPE_MOUSE, ACTION_HOVER_ENTER, 250, 750);
            p.stroke(ACTION_DOWN, 500);
            float h = p.half;
            p.stroke(ACTION_MOVE, 500-h, 500-2*h, 500-3*h);
            p.stroke(ACTION_MOVE, 500-2*h, 500-h, 500+h);
            p.stroke(ACTION_UP, 500+h);
            assertEquals(Arrays.asList(-1, 1, 1), p.ticks);
            assertEquals(.25f, p.x, .001f);
            assertEquals(.75f, p.y, .001f);
            assertTrue(p.contacts.isEmpty());
            assertNull(p.timeout);
        });
    }

    @Test public void separateMovesWorkWithoutTouchSupportAndUseInitialPosition() {
        ui(() -> {
            Pad p = new Pad(true);
            p.input.nativeTouch(false);
            p.stroke(ACTION_DOWN, 250);
            p.stroke(ACTION_MOVE, 250 + p.half);
            assertTrue(p.ticks.isEmpty());
            p.stroke(ACTION_MOVE, 250 + 2 * p.half - .25f);
            p.stroke(ACTION_UP, 250 + 2 * p.half);
            assertEquals(Arrays.asList(1), p.ticks);
            assertEquals(.5f, p.x, .001f);
            assertEquals(.25f, p.y, .001f);
            assertTrue(p.contacts.isEmpty());
        });
    }

    @Test public void fingersNonzeroDevicesAndOtherBrandsNeverWait() {
        ui(() -> {
            Pad p = new Pad(true);
            p.send(0, TOOL_TYPE_FINGER, ACTION_DOWN, 500, 250);
            assertEquals(Arrays.asList(true), p.contacts);
            p.send(0, TOOL_TYPE_FINGER, ACTION_UP, 500, 250);
            p.send(4, TOOL_TYPE_UNKNOWN, ACTION_DOWN, 500, 250);
            assertEquals(Arrays.asList(true, false, true), p.contacts);
            assertNull(p.timeout);
            Pad other = new Pad(false);
            other.stroke(ACTION_DOWN, 500);
            assertEquals(Arrays.asList(true), other.contacts);
        });
    }

    @Test public void tapAndReversingHalfStepsRemainNativeTouch() {
        ui(() -> {
            Pad p = new Pad(true);
            p.stroke(ACTION_DOWN, 500);
            assertTrue(p.contacts.isEmpty());
            p.stroke(ACTION_UP, 500);
            assertEquals(Arrays.asList(true, false), p.contacts);
            p.contacts.clear();
            p.stroke(ACTION_DOWN, 500);
            p.stroke(ACTION_MOVE, 500 + p.half);
            p.stroke(ACTION_MOVE, 500);
            p.stroke(ACTION_UP, 500);
            assertEquals(Arrays.asList(true, true, true, false), p.contacts);
            assertTrue(p.ticks.isEmpty());
            assertNull(p.timeout);
        });
    }

    @Test public void slowAndDiagonalStrokesCannotStartScrolling() {
        ui(() -> {
            Pad p = new Pad(true);
            p.stroke(ACTION_DOWN, 500);
            p.time += 60;
            p.stroke(ACTION_MOVE, 500 + p.half);
            p.stroke(ACTION_UP, 500 + p.half);
            p.stroke(ACTION_DOWN, 500);
            p.send(0, TOOL_TYPE_UNKNOWN, ACTION_MOVE, 505, 500 + p.half);
            p.stroke(ACTION_UP, 500 + p.half);
            assertEquals(Arrays.asList(true, true, false, true, true, false), p.contacts);
            assertTrue(p.ticks.isEmpty());
        });
    }

    @Test public void deadlineReplaysOnceButCancelAndResetDiscardPendingSamples() {
        ui(() -> {
            Pad p = new Pad(true);
            p.stroke(ACTION_DOWN, 500);
            p.stroke(ACTION_MOVE, 500 + p.half);
            assertNotNull(p.timeout);
            p.timeout.run();
            assertNull(p.timeout);
            p.stroke(ACTION_UP, 500 + p.half);
            assertEquals(Arrays.asList(true, true, false), p.contacts);
            p.contacts.clear();
            p.stroke(ACTION_DOWN, 500);
            p.stroke(ACTION_CANCEL, 500);
            assertNull(p.timeout);
            p.stroke(ACTION_DOWN, 500);
            p.stroke(ACTION_MOVE, 500 + p.half);
            p.input.reset();
            p.stroke(ACTION_MOVE, 500 + 2 * p.half);
            p.stroke(ACTION_UP, 500 + 2 * p.half);
            assertNull(p.timeout);
            assertTrue(p.contacts.isEmpty());
            assertTrue(p.ticks.isEmpty());
        });
    }
}
