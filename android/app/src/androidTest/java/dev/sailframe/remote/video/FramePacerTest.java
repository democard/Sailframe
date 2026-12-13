package dev.sailframe.remote.video;

import org.junit.Test;

import static org.junit.Assert.*;

public final class FramePacerTest {
    private static final long SECOND = 1_000_000_000L;

    @Test public void everyIntegerCapOnFourPanelsWithUpstreamPresetRounding() {
        for (int hz : new int[]{60, 90, 120, 144}) {
            for (int fps = 1; fps <= 144; ++fps) {
                int source = fps <= 30 ? 30 : fps <= 60 ? 60 : fps <= 120 ? 120 : 144;
                String label = source + " -> " + fps + " on " + hz + " Hz";
                FramePacer pacer = new FramePacer();
                int previous = -1, previousSource = -1, count = 0;
                for (int tick = 0; tick < 5 * hz; ++tick) {
                    int newest = tick * source / hz;
                    if (newest != previousSource) pacer.offer();
                    previousSource = newest;
                    if (pacer.take(tick * SECOND / hz, fps)) {
                        if (previous >= 0) {
                            int gap = tick - previous;
                            assertTrue(label, gap >= Math.max(1, hz / fps));
                            assertTrue(label, gap <= (hz + fps - 1) / fps);
                        }
                        previous = tick;
                        ++count;
                    }
                    if ((tick + 1) % hz == 0) {
                        assertEquals(label, Math.min(fps, hz), count);
                        count = 0;
                    }
                }
            }
        }
    }

    @Test public void slightlyEarlyVsyncDoesNotDropAWholeStandardFrame() {
        for (int fps : new int[]{30, 60, 120, 144}) {
            FramePacer pacer = new FramePacer();
            int hz = fps == 144 ? 144 : 120;
            for (int i = 0; i < hz * 5; ++i) {
                pacer.offer();
                long jitter = (i % 3 - 1) * 180_000L;
                assertEquals(i % (hz / fps) == 0, pacer.take(SECOND + i * SECOND / hz + jitter, fps));
            }
        }
    }

    @Test public void coalescesBurstsKeepsTheLastFrameAndSleepsWhenStatic() {
        FramePacer pacer = new FramePacer();
        assertTrue(pacer.offer());
        assertTrue(pacer.take(0, 1));
        assertTrue(pacer.offer());
        for (int tick = 1; tick < 144; ++tick) {
            assertFalse(pacer.offer());
            assertFalse(pacer.take(tick * SECOND / 144, 1));
        }
        assertTrue(pacer.pending());
        assertTrue(pacer.take(SECOND, 1));
        assertFalse(pacer.pending());
        assertFalse(pacer.take(20 * SECOND, 144));
        pacer.offer();
        assertTrue(pacer.take(20 * SECOND, 1));
        pacer.offer();
        assertFalse(pacer.take(20 * SECOND + SECOND / 2, 1));
    }

    @Test public void changingTheRateRecalculatesAPendingDeadlineWithoutAnotherArrival() {
        FramePacer pacer = new FramePacer();
        pacer.offer();
        assertTrue(pacer.take(0, 1));
        pacer.offer();
        assertFalse(pacer.take(SECOND / 144, 1));
        assertTrue(pacer.take(2 * SECOND / 144, 144));
        pacer.offer();
        assertFalse(pacer.take(3 * SECOND / 144, 24));
        assertTrue(pacer.take(8 * SECOND / 144, 24));
        assertFalse(pacer.take(9 * SECOND / 144, 144));
    }

    @Test public void immediateTakeConsumesEveryDirtyFrameWithoutJitterDrops() {
        FramePacer pacer = new FramePacer();
        assertFalse(pacer.takeImmediate());
        assertTrue(pacer.offer());
        assertTrue(pacer.pending());
        assertTrue(pacer.takeImmediate());
        assertFalse(pacer.pending());
        assertFalse(pacer.takeImmediate());
        pacer.offer();
        assertTrue(pacer.take(SECOND, 60));
        pacer.offer();
        assertFalse(pacer.take(SECOND + SECOND / 120, 60));
        assertTrue(pacer.take(SECOND + SECOND / 60, 60));
    }
}
