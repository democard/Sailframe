package dev.sailframe.remote;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;

import org.junit.Test;

public final class BackgroundResumeTest {
    @Test
    public void consumesOnceWithinWindow() {
        BackgroundResume gate = new BackgroundResume();
        gate.arm("123456789", 1_000L);
        assertEquals("123456789", gate.consumeIfReady(1_000L + BackgroundResume.WINDOW_MS));
        assertNull(gate.consumeIfReady(2_000L));
    }

    @Test
    public void expiresAfterWindow() {
        BackgroundResume gate = new BackgroundResume();
        gate.arm("123456789", 1_000L);
        assertNull(gate.consumeIfReady(1_000L + BackgroundResume.WINDOW_MS + 1L));
    }

    @Test
    public void cancelPreventsResume() {
        BackgroundResume gate = new BackgroundResume();
        gate.arm("123456789", 5_000L);
        gate.cancel();
        assertNull(gate.consumeIfReady(6_000L));
    }
}
