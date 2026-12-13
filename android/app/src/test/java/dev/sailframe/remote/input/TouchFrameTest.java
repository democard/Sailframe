package dev.sailframe.remote.input;

import org.junit.Test;

import java.nio.charset.StandardCharsets;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

public class TouchFrameTest {
    @Test public void cancelAndDefaultFramesAreNotCoalescable() {
        assertFalse(TouchFrame.CANCEL.coalescable);
        assertFalse(TouchFrame.CANCEL.contactsRemain);

        TouchFrame edge = new TouchFrame(
                new StringBuilder(TouchFrame.HEADER).append("[0,0,0.5,0.5]"), true);
        assertFalse(edge.coalescable);
        assertTrue(edge.contactsRemain);
        assertEquals("{\"type\":17,\"display\":0,\"contacts\":[[0,0,0.5,0.5]]}",
                new String(edge.bytes, StandardCharsets.UTF_8));
    }

    @Test public void moveFrameMarksCoalescableWithoutChangingPayload() {
        TouchFrame move = new TouchFrame(
                new StringBuilder(TouchFrame.HEADER).append("[0,1,0.25,0.75]"), true, true);
        assertTrue(move.coalescable);
        assertTrue(move.contactsRemain);
        assertEquals("{\"type\":17,\"display\":0,\"contacts\":[[0,1,0.25,0.75]]}",
                new String(move.bytes, StandardCharsets.UTF_8));
    }
}
