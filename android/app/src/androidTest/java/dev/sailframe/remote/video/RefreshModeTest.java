package dev.sailframe.remote.video;

import org.junit.Test;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

public final class RefreshModeTest {
    @Test public void lowestWholeCadenceWinsRegardlessOfModeOrder() {
        assertEquals(120f, RefreshMode.choose(24, 144, 60, 120), 0f);
        assertEquals(144f, RefreshMode.choose(72, 60, 120, 144), 0f);
        assertEquals(60f, RefreshMode.choose(60, 120, 144, 60), 0f);
    }

    @Test public void fractionalDisplayModesKeepTheirReportedRates() {
        assertEquals(59.94f, RefreshMode.choose(60, 59.94f, 120), 0f);
        assertEquals(119.88f, RefreshMode.choose(24, 144, 119.88f), 0f);
        assertEquals(60f, RefreshMode.choose(60, 59.94f, 60), 0f);
    }

    @Test public void fastestModeWinsWhenNoMultipleFits() {
        assertEquals(144f, RefreshMode.choose(90, 60, 144, 120), 0f);
        assertEquals(120f, RefreshMode.choose(90, 60, 120), 0f);
        assertEquals(120f, RefreshMode.choose(165, 120, 60), 0f);
        assertEquals(144f, RefreshMode.choose(60, 59, 144), 0f);
    }

    @Test public void noValidVoteReturnsZero() {
        assertEquals(0f, RefreshMode.choose(60), 0f);
        assertEquals(0f, RefreshMode.choose(0, 60, 120), 0f);
        assertEquals(0f, RefreshMode.choose(60, Float.NaN, Float.POSITIVE_INFINITY, 0, -90), 0f);
        assertEquals(60f, RefreshMode.choose(60, Float.NaN, 60, Float.POSITIVE_INFINITY), 0f);
    }

    @Test public void fallbackOnlyReplacesAHighVoteWhenItCanImproveTheActiveMode() {
        assertTrue(RefreshMode.improvesRefresh(144, 60, 120));
        assertFalse(RefreshMode.improvesRefresh(144, 60, 60));
        assertFalse(RefreshMode.improvesRefresh(144, 119.88f, 120));
        assertFalse(RefreshMode.improvesRefresh(144, 120, 90));
        assertFalse(RefreshMode.improvesRefresh(144, 60, 143.9f));
        assertFalse(RefreshMode.needsFallback(144, 143.9f));
        assertFalse(RefreshMode.needsFallback(144, 0));
        assertFalse(RefreshMode.needsFallback(120, 60));
    }
}
