package dev.sailframe.remote;

import static android.view.InputDevice.*;
import static android.view.MotionEvent.*;
import static org.junit.Assert.*;

import android.app.Instrumentation;
import android.content.Intent;
import android.graphics.drawable.BitmapDrawable;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.os.SystemClock;
import android.view.*;
import androidx.test.platform.app.InstrumentationRegistry;
import dev.sailframe.remote.engine.CursorImage;
import dev.sailframe.remote.engine.CursorImageTest;
import dev.sailframe.remote.engine.CursorState;
import dev.sailframe.remote.input.Controls;
import dev.sailframe.remote.input.TouchFrame;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.function.Consumer;
import org.json.JSONException;
import org.json.JSONObject;
import org.junit.Test;

/** Exercise Android window dispatch over a real SurfaceView, without opening a connection. */
public class DesktopViewTest implements Controls.Sink {
    private final Instrumentation runner = InstrumentationRegistry.getInstrumentation();
    private final ArrayList<Integer> mouse = new ArrayList<>();
    private final ArrayList<float[]> positions = new ArrayList<>();
    private final ArrayList<TouchFrame> touch = new ArrayList<>();
    private MainActivity activity;
    private Controls controls;
    private DesktopView desktop;

    @Override public void key(int vk, boolean down) { fail("unexpected key"); }

    @Override public void pointer(float x, float y, int flag, int wheel) {
        mouse.add(flag);
        positions.add(new float[] {x, y});
    }

    @Override public void touch(TouchFrame frame) {
        touch.add(frame);
    }

    private void dispatch(int action, int source, int buttons) {
        int[] origin = new int[2];
        desktop.getLocationInWindow(origin);
        long now = SystemClock.uptimeMillis();
        PointerProperties tool = new PointerProperties();
        tool.id = 0;
        tool.toolType = source == SOURCE_MOUSE ? TOOL_TYPE_MOUSE : TOOL_TYPE_FINGER;
        PointerCoords xy = new PointerCoords();
        xy.x = origin[0] + desktop.getWidth() / 4f;
        xy.y = origin[1] + desktop.getHeight() / 2f;
        MotionEvent event = MotionEvent.obtain(now, now, action, 1,
                new PointerProperties[] {tool}, new PointerCoords[] {xy}, 0, buttons,
                1, 1, 0, 0, source, 0);
        try {
            if (action == ACTION_HOVER_MOVE) activity.dispatchGenericMotionEvent(event);
            else activity.dispatchTouchEvent(event);
        } finally {
            event.recycle();
        }
    }

    private static CursorState cursor(int mode, int reason, boolean update, String id) {
        try {
            return new CursorState(new JSONObject().put("render_mode", mode)
                    .put("hidden_reason", reason).put("position_update", update)
                    .put("position_valid", true).put("x", .9).put("y", .1).put("image_id", id));
        } catch (JSONException e) {
            throw new AssertionError(e);
        }
    }

    private void fittedDesktop(int w, int h, Consumer<FrameLayout> check) {
        Intent launch = new Intent(runner.getTargetContext(), MainActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        activity = (MainActivity) runner.startActivitySync(launch);
        FrameLayout[] frame = new FrameLayout[1];
        try {
            runner.runOnMainSync(() -> {
                controls = new Controls(this);
                controls.attach(activity.getWindow());
                controls.nativeTouch(true);
                desktop = new DesktopView(activity.ui, new SurfaceView(activity), controls);
                frame[0] = new FrameLayout(activity);
                frame[0].addView(desktop, new FrameLayout.LayoutParams(w, h, Gravity.CENTER));
                desktop.letterbox(frame[0]);
                activity.setContentView(frame[0]);
            });
            runner.waitForIdleSync();
            for (int i = 0; i < 50 && !activity.hasWindowFocus(); i++) SystemClock.sleep(50);
            runner.runOnMainSync(() -> {
                assertTrue(activity.hasWindowFocus());
                controls.active(true);
                // Reproduce the actual tablet geometry even on a smaller test display.
                frame[0].measure(View.MeasureSpec.makeMeasureSpec(2800, View.MeasureSpec.EXACTLY),
                        View.MeasureSpec.makeMeasureSpec(1840, View.MeasureSpec.EXACTLY));
                frame[0].layout(0, 0, 2800, 1840);
                check.accept(frame[0]);
            });
        } finally {
            runner.runOnMainSync(() -> {
                if (controls != null) controls.close();
                activity.finish();
            });
        }
    }

    private static void send(View root, int action, int source, int buttons, float x, float y) {
        long now = SystemClock.uptimeMillis();
        PointerProperties tool = new PointerProperties();
        tool.id = 0;
        tool.toolType = source == SOURCE_MOUSE ? TOOL_TYPE_MOUSE : TOOL_TYPE_FINGER;
        PointerCoords xy = new PointerCoords();
        xy.x = x;
        xy.y = y;
        if (action == ACTION_SCROLL) xy.setAxisValue(AXIS_VSCROLL, 1f);
        MotionEvent event = MotionEvent.obtain(now, now, action, 1,
                new PointerProperties[] {tool}, new PointerCoords[] {xy}, 0, buttons,
                1, 1, 9, 0, source, 0);
        try {
            if (action == ACTION_HOVER_MOVE || action == ACTION_SCROLL)
                root.dispatchGenericMotionEvent(event);
            else root.dispatchTouchEvent(event);
        } finally {
            event.recycle();
        }
    }

    private void lastPosition(float x, float y) {
        assertFalse(positions.isEmpty());
        float[] last = positions.get(positions.size() - 1);
        assertEquals(x, last[0], .0001f);
        assertEquals(y, last[1], .0001f);
    }

    @Test public void actualMatePadLetterboxPinsCursorAndDoesNotClickTheMargins() throws Exception {
        CursorImage image = CursorImage.decode(CursorImageTest.sample());
        assertNotNull(image);
        fittedDesktop(2800, 1750, frame -> {
            assertEquals(0, desktop.getLeft());
            assertEquals(45, desktop.getTop());
            assertEquals(1795, desktop.getBottom());
            desktop.desktopWidth(2800);
            desktop.store(image);
            desktop.synchronize(cursor(1, 0, true, image.id));
            ImageView pointer = (ImageView) desktop.getChildAt(1);

            send(frame, ACTION_HOVER_MOVE, SOURCE_MOUSE, 0, 700, 20);
            lastPosition(.25f, 0);
            assertEquals(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_NULL), frame.getPointerIcon());
            assertEquals(View.VISIBLE, pointer.getVisibility());
            assertEquals(.25f * 2799 - image.hotX, pointer.getTranslationX(), .01f);
            assertEquals(-image.hotY, pointer.getTranslationY(), .01f);
            assertTrue(desktop.getClipChildren());

            // A delayed host position must not pull the edge cursor back into the image.
            desktop.synchronize(cursor(1, 0, true, image.id));
            assertEquals(.25f * 2799 - image.hotX, pointer.getTranslationX(), .01f);
            assertEquals(-image.hotY, pointer.getTranslationY(), .01f);

            send(frame, ACTION_HOVER_MOVE, SOURCE_MOUSE, 0, 2100, 1820);
            lastPosition(.75f, 1);
            assertEquals(.75f * 2799 - image.hotX, pointer.getTranslationX(), .01f);
            assertEquals(1749 - image.hotY, pointer.getTranslationY(), .01f);
            int before = mouse.size();
            send(frame, ACTION_DOWN, SOURCE_MOUSE, BUTTON_PRIMARY, 2100, 1820);
            send(frame, ACTION_UP, SOURCE_MOUSE, 0, 2100, 1820);
            send(frame, ACTION_SCROLL, SOURCE_MOUSE, 0, 2100, 1820);
            send(frame, ACTION_DOWN, SOURCE_TOUCHSCREEN, 0, 700, 20);
            send(frame, ACTION_UP, SOURCE_TOUCHSCREEN, 0, 700, 20);
            assertEquals("The margins are not remote click or scroll targets", before, mouse.size());
            assertTrue(touch.isEmpty());

            send(frame, ACTION_HOVER_MOVE, SOURCE_MOUSE, 0, 700, 920);
            lastPosition(.25f, .5f);
            assertEquals(View.INVISIBLE, pointer.getVisibility());
            assertNotEquals(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_NULL), desktop.getPointerIcon());

            // A drag started in the image still releases, even after it crosses a margin.
            send(frame, ACTION_DOWN, SOURCE_MOUSE, BUTTON_PRIMARY, 1400, 920);
            send(frame, ACTION_MOVE, SOURCE_MOUSE, BUTTON_PRIMARY, 1400, 1820);
            send(frame, ACTION_UP, SOURCE_MOUSE, 0, 1400, 1820);
            lastPosition(.5f, 1);
            assertEquals(Integer.valueOf(2), mouse.get(mouse.size() - 1));
            assertEquals(View.VISIBLE, pointer.getVisibility());
        });
    }

    @Test public void pillarboxUsesItsOwnOriginAndDoesNotStealLocalControls() {
        fittedDesktop(1150, 1840, frame -> {
            assertEquals(825, desktop.getLeft());
            assertEquals(0, desktop.getTop());
            send(frame, ACTION_HOVER_MOVE, SOURCE_MOUSE, 0, 100, 460);
            lastPosition(0, .25f);
            send(frame, ACTION_HOVER_MOVE, SOURCE_MOUSE, 0, 2700, 1380);
            lastPosition(1, .75f);
            send(frame, ACTION_HOVER_MOVE, SOURCE_MOUSE, 0, 1400, 920);
            lastPosition(.5f, .5f);

            View localControl = new View(activity);
            localControl.setPointerIcon(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_ARROW));
            localControl.setOnHoverListener((v, event) -> true);
            frame.addView(localControl, new FrameLayout.LayoutParams(100, 100, Gravity.TOP | Gravity.LEFT));
            localControl.layout(0, 0, 100, 100);
            int before = mouse.size();
            send(frame, ACTION_HOVER_MOVE, SOURCE_MOUSE, 0, 50, 50);
            assertEquals(before, mouse.size());
            assertEquals(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_ARROW), localControl.getPointerIcon());
        });
    }

    @Test public void windowRoutesToFittedSurfaceAndReleasesOnLossOfFocus() throws Exception {
        CursorImage first = CursorImage.decode(CursorImageTest.sample());
        CursorImage next = CursorImage.decode(CursorImageTest.sample().put("image_id", "42")
                .put("hotspot_x", 0).put("hotspot_y", 0));
        assertNotNull(first);
        assertNotNull(next);
        Intent launch = new Intent(runner.getTargetContext(), MainActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        activity = (MainActivity) runner.startActivitySync(launch);
        try {
            runner.runOnMainSync(() -> {
                controls = new Controls(this);
                controls.attach(activity.getWindow());
                desktop = new DesktopView(activity.ui, new SurfaceView(activity), controls);
                activity.setContentView(desktop, activity.ui.at(240, 140, Gravity.CENTER, 0, 0));
            });
            runner.waitForIdleSync();
            for (int i = 0; i < 50 && !activity.hasWindowFocus(); i++) SystemClock.sleep(50);
            runner.runOnMainSync(() -> {
                assertTrue(activity.hasWindowFocus());
                assertTrue(desktop.getWidth() > 0);
                ImageView pointer = (ImageView) desktop.getChildAt(1);
                controls.nativeTouch(true);
                dispatch(ACTION_DOWN, SOURCE_TOUCHSCREEN, 0);
                dispatch(ACTION_UP, SOURCE_TOUCHSCREEN, 0);
                assertTrue(touch.isEmpty());

                controls.active(true);
                dispatch(ACTION_DOWN, SOURCE_TOUCHSCREEN, 0);
                dispatch(ACTION_UP, SOURCE_TOUCHSCREEN, 0);
                assertEquals(2, touch.size());
                assertTrue(touch.get(0).contactsRemain);
                assertFalse(touch.get(1).contactsRemain);
                assertTrue(mouse.isEmpty());

                desktop.desktopWidth(desktop.getWidth() / 2);
                desktop.synchronize(cursor(1, 0, true, first.id));
                assertEquals(View.INVISIBLE, pointer.getVisibility());
                desktop.store(first);
                assertEquals(View.VISIBLE, pointer.getVisibility());
                assertSame(first.bitmap, ((BitmapDrawable) pointer.getDrawable()).getBitmap());
                assertEquals(2, pointer.getScaleX(), .01);
                assertEquals(.9 * (desktop.getWidth() - 1) - 2, pointer.getTranslationX(), .01);
                assertEquals(.1 * (desktop.getHeight() - 1) - 4, pointer.getTranslationY(), .01);

                desktop.synchronize(cursor(3, 2, false, ""));
                dispatch(ACTION_HOVER_MOVE, SOURCE_MOUSE, 0);
                PointerIcon original = desktop.getPointerIcon();
                assertNotNull(original);
                assertNotEquals(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_NULL), original);
                assertNotEquals(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_ARROW), original);
                assertEquals(View.INVISIBLE, pointer.getVisibility());

                // A state sent ahead of its bitmap must not flash a fallback arrow.
                desktop.synchronize(cursor(1, 0, true, first.id));
                desktop.synchronize(cursor(1, 0, false, next.id));
                assertSame(original, desktop.getPointerIcon());
                desktop.store(next);
                PointerIcon second = desktop.getPointerIcon();
                assertNotSame(original, second);
                desktop.store(first);
                assertSame(second, desktop.getPointerIcon());
                desktop.synchronize(cursor(1, 0, true, first.id));
                assertSame(original, desktop.getPointerIcon());
                desktop.synchronize(cursor(3, 3, false, ""));
                assertSame(original, desktop.getPointerIcon());

                dispatch(ACTION_DOWN, SOURCE_TOUCHSCREEN, 0);
                assertEquals(View.INVISIBLE, pointer.getVisibility());
                dispatch(ACTION_HOVER_MOVE, SOURCE_MOUSE, 0);
                dispatch(ACTION_UP, SOURCE_TOUCHSCREEN, 0);
                assertSame(original, desktop.getPointerIcon());
                assertEquals(4, touch.size());
                dispatch(ACTION_DOWN, SOURCE_MOUSE, BUTTON_PRIMARY);
                dispatch(ACTION_UP, SOURCE_MOUSE, 0);
                assertEquals(Arrays.asList(0, 0, 1, 2), mouse);
                desktop.synchronize(cursor(2, 0, false, next.id));
                assertEquals(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_NULL),
                        desktop.getPointerIcon());
                desktop.synchronize(cursor(1, 0, true, next.id));
                assertSame(second, desktop.getPointerIcon());
                desktop.deviceRemoved(0);
                assertEquals(View.VISIBLE, pointer.getVisibility());
                desktop.synchronize(cursor(2, 0, false, next.id));
                assertEquals(View.INVISIBLE, pointer.getVisibility());

                dispatch(ACTION_DOWN, SOURCE_TOUCHSCREEN, 0);
                controls.active(false);
                assertSame(TouchFrame.CANCEL, touch.get(5));
                dispatch(ACTION_UP, SOURCE_TOUCHSCREEN, 0);
                controls.nativeTouch(false);
                controls.active(true);
                dispatch(ACTION_DOWN, SOURCE_TOUCHSCREEN, 0);
                dispatch(ACTION_UP, SOURCE_TOUCHSCREEN, 0);
                assertEquals(6, touch.size());
                assertEquals(Arrays.asList(0, 0, 1, 2), mouse);
            });
        } finally {
            runner.runOnMainSync(() -> {
                if (controls != null) controls.close();
                activity.finish();
            });
        }
    }
}
