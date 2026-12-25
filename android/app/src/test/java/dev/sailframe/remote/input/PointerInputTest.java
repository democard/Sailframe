package dev.sailframe.remote.input;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import android.view.MotionEvent;
import java.util.ArrayList;
import java.util.List;
import org.junit.Test;

public final class PointerInputTest {
    private record Event(float x, float y, int flag, int wheel) {}

    private static final class RecordingSink implements Controls.Sink {
        final List<Event> events = new ArrayList<>();

        @Override public void key(int vk, boolean down) {}

        @Override public void pointer(float x, float y, int flag, int wheel) {
            events.add(new Event(x, y, flag, wheel));
        }
    }

    @Test
    public void buttonlessMouseDragPressesLeftBeforeDraggingAndSurvivesSecondFinger() {
        RecordingSink sink = new RecordingSink();
        PointerInput input = new PointerInput(sink, false);

        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_DOWN,
                500f, 300f, 0, 0, false, 0f, 0f));
        assertTrue(sink.events.isEmpty());

        // Move slightly inside slop: still waiting before deciding tap/right-click vs drag.
        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_MOVE,
                502f, 303f, 0, 0, false, 0f, 0f));
        assertTrue(sink.events.isEmpty());

        // Drag past slop: must emit LEFTDOWN at press position first, then drag MOVE.
        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_MOVE,
                500f, 320f, 0, 0, false, 0f, 0f));
        assertEquals(2, sink.events.size());
        assertEquals(1, sink.events.get(0).flag());
        assertEquals(0.5f, sink.events.get(0).x(), 1e-4f);
        assertEquals(0.3f, sink.events.get(0).y(), 1e-4f);
        assertEquals(0, sink.events.get(1).flag());
        assertEquals(0.32f, sink.events.get(1).y(), 1e-4f);

        // Second finger touches/lifts on clickpad mid-drag without releasing left button.
        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_POINTER_DOWN,
                500f, 350f, 0, 0, true, 0f, 0f));
        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_MOVE,
                500f, 400f, 0, 0, false, 0f, 0f));
        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_POINTER_UP,
                500f, 400f, 0, 0, true, 0f, 0f));
        assertEquals(3, sink.events.size());
        assertEquals(0, sink.events.get(2).flag());

        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_UP,
                500f, 420f, 0, 0, false, 0f, 0f));
        assertEquals(4, sink.events.size());
        assertEquals(2, sink.events.get(3).flag());
    }

    @Test
    public void buttonlessDownFollowedByRightButtonDoesNotLeakLeftClick() {
        RecordingSink sink = new RecordingSink();
        PointerInput input = new PointerInput(sink, false);

        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_DOWN,
                200f, 200f, 0, 0, true, 0f, 0f));
        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_BUTTON_PRESS,
                200f, 200f, MotionEvent.BUTTON_SECONDARY, MotionEvent.BUTTON_SECONDARY,
                true, 0f, 0f));

        assertEquals(1, sink.events.size());
        assertEquals(3, sink.events.get(0).flag());

        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_BUTTON_RELEASE,
                200f, 200f, 0, MotionEvent.BUTTON_SECONDARY, true, 0f, 0f));
        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_UP,
                200f, 200f, 0, 0, true, 0f, 0f));
        assertEquals(2, sink.events.size());
        assertEquals(4, sink.events.get(1).flag());
    }

    @Test
    public void lateButtonStateOnMoveEmitsLeftDownImmediately() {
        RecordingSink sink = new RecordingSink();
        PointerInput input = new PointerInput(sink, false);

        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_DOWN,
                980f, 500f, 0, 0, false, 0f, 0f));
        // Only 1px delta, well under slop, but driver now reports BUTTON_PRIMARY held.
        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_MOVE,
                980f, 501f, MotionEvent.BUTTON_PRIMARY, 0, false, 0f, 0f));

        assertEquals(2, sink.events.size());
        assertEquals(1, sink.events.get(0).flag());
        assertEquals(0, sink.events.get(1).flag());
    }

    @Test
    public void buttonlessQuickTapEmitsLeftClick() {
        RecordingSink sink = new RecordingSink();
        PointerInput input = new PointerInput(sink, false);

        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_DOWN,
                100f, 100f, 0, 0, false, 0f, 0f));
        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_UP,
                101f, 101f, 0, 0, false, 0f, 0f));

        assertEquals(2, sink.events.size());
        assertEquals(1, sink.events.get(0).flag());
        assertEquals(2, sink.events.get(1).flag());
    }

    @Test
    public void hoverMoveWithoutButtonsReleasesStaleLeftHold() {
        RecordingSink sink = new RecordingSink();
        PointerInput input = new PointerInput(sink, false);

        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_BUTTON_PRESS,
                400f, 400f, MotionEvent.BUTTON_PRIMARY, MotionEvent.BUTTON_PRIMARY,
                false, 0f, 0f));
        assertEquals(1, sink.events.size());
        assertEquals(1, sink.events.get(0).flag());

        // Hover move with zero buttonState acts as safety release if BUTTON_RELEASE/UP was dropped.
        assertTrue(input.mouseEvent(1000, 1000, 8f, MotionEvent.ACTION_HOVER_MOVE,
                450f, 450f, 0, 0, false, 0f, 0f));

        assertEquals(3, sink.events.size());
        assertEquals(2, sink.events.get(1).flag());
        assertEquals(0, sink.events.get(2).flag());
    }
}
