package dev.sailframe.remote;

import static org.junit.Assert.*;

import org.junit.Test;

public final class FrameLimitTest {
    @Test
    public void anyIntegerInRangeMapsToTheSmallestCompatibleHostRate() {
        for (int n = 1; n <= 144; n++) {
            assertEquals(n, FrameLimit.read(Integer.toString(n)));
            assertEquals(n <= 30 ? 30 : n <= 60 ? 60 : n <= 120 ? 120 : 144, FrameLimit.request(n));
        }
        for (String s : new String[] {"", "0", "-1", "36.5", "145", "1200", "ABC"})
            assertEquals(0, FrameLimit.read(s));
        assertThrows(IllegalArgumentException.class, () -> FrameLimit.request(0));
        assertThrows(IllegalArgumentException.class, () -> FrameLimit.request(145));
    }
}
