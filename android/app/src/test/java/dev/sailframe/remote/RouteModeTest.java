package dev.sailframe.remote;

import org.junit.Test;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

public class RouteModeTest {
    @Test public void normalizesOutOfRangeToAuto() {
        assertEquals(RouteMode.AUTO, RouteMode.normalize(-1));
        assertEquals(RouteMode.AUTO, RouteMode.normalize(RouteMode.AUTO));
        assertEquals(RouteMode.DIRECT, RouteMode.normalize(RouteMode.DIRECT));
        assertEquals(RouteMode.RELAY, RouteMode.normalize(RouteMode.RELAY));
        assertEquals(RouteMode.AUTO, RouteMode.normalize(99));
    }

    @Test public void mapsLabelsAndDirectPathsCleanly() {
        assertEquals("自动", RouteMode.label(RouteMode.AUTO));
        assertEquals("直连", RouteMode.label(RouteMode.DIRECT));
        assertEquals("中继", RouteMode.label(RouteMode.RELAY));
        assertEquals("自动", RouteMode.label(42));

        assertTrue(RouteMode.isDirectPath("局域网"));
        assertTrue(RouteMode.isDirectPath("P2P"));
        assertTrue(RouteMode.isDirectPath("直连"));
        assertFalse(RouteMode.isDirectPath("中继"));
        assertFalse(RouteMode.isDirectPath(""));
    }
}
