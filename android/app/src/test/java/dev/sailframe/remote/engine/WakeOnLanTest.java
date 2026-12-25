package dev.sailframe.remote.engine;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public final class WakeOnLanTest {
    @Test
    public void builds102ByteMagicPacketForColonAndDashMac() {
        byte[] a = WakeOnLan.buildMagicPacket("AA:BB:CC:01:02:FF");
        byte[] b = WakeOnLan.buildMagicPacket("aa-bb-cc-01-02-ff");
        assertEquals(102, a.length);
        assertEquals(102, b.length);
        for (int i = 0; i < 6; i++) {
            assertEquals((byte) 0xff, a[i]);
            assertEquals((byte) 0xff, b[i]);
        }
        byte[] expected = {(byte) 0xAA, (byte) 0xBB, (byte) 0xCC, 0x01, 0x02, (byte) 0xFF};
        for (int rep = 0; rep < 16; rep++) {
            for (int j = 0; j < 6; j++) {
                assertEquals(expected[j], a[6 + rep * 6 + j]);
                assertEquals(expected[j], b[6 + rep * 6 + j]);
            }
        }
        assertEquals("AA:BB:CC:01:02:FF", WakeOnLan.normalizeMac("aa-bb-cc-01-02-ff"));
        assertTrue(WakeOnLan.isValidMac("00:11:22:33:44:55"));
        assertFalse(WakeOnLan.isValidMac("00:11:22:33:44"));
        assertFalse(WakeOnLan.isValidMac("GG:11:22:33:44:55"));
        assertFalse(WakeOnLan.isValidMac("00:11-22:33:44:55"));
    }

    @Test(expected = IllegalArgumentException.class)
    public void rejectsMalformedMac() {
        WakeOnLan.buildMagicPacket("not-a-mac");
    }
}
