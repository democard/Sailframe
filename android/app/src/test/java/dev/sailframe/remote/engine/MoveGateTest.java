package dev.sailframe.remote.engine;

import org.junit.Test;

import static org.junit.Assert.*;

public class MoveGateTest {
    @Test public void regularPanelSamplesDoNotQueueBehindAnEightMillisecondTimer() {
        for (int hz : new int[]{60, 90, 120, 125, 130, 144}) {
            Link.MoveGate gate = new Link.MoveGate();
            for (int i = 0; i <= hz; ++i) {
                long now = 100 + i * 1000L / hz;
                long ticket = gate.reserve();
                assertTrue(gate.current(ticket));
                assertEquals(0, gate.delay(now, hz, false));
                gate.dispatched(now);
            }
        }
    }

    @Test public void displayChangesAndDragKeepTheirOwnBounds() {
        Link.MoveGate gate = new Link.MoveGate();
        gate.reserve();
        gate.dispatched(100);
        assertEquals(8, gate.delay(100, 0, false));
        assertEquals(8, gate.delay(100, 120, false));
        assertEquals(6, gate.delay(100, 144, false));
        assertEquals(6, gate.delay(100, 240, false));
        assertEquals(4, gate.delay(100, 144, true));
        assertEquals(0, gate.delay(104, 60, true));
    }

    @Test public void canceledTimerCannotConsumeTheNextGesturesSlot() {
        Link.MoveGate gate = new Link.MoveGate();
        gate.reserve();
        gate.dispatched(100);
        long old = gate.reserve();
        assertEquals(5, gate.delay(101, 144, false));
        assertEquals(0, gate.reserve()); // coalesce
        gate.reset(); // up, cancel, or surface switch
        long next = gate.reserve();
        assertFalse(gate.current(old));
        assertTrue(gate.current(next));
        assertEquals(0, gate.reserve());
        assertEquals(0, gate.delay(102, 144, false));
        gate.dispatched(102);
        assertFalse(gate.current(next));
        assertFalse(gate.current(0));
    }
}
