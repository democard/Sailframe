package dev.sailframe.remote.engine;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public final class DirectNetworkTest {
    @Test public void rejectsVpnOrOfflineNetworks() {
        assertEquals(-1, DirectNetwork.scoreNetwork(false, true, true, true, false, false));
        assertEquals(-1, DirectNetwork.scoreNetwork(true, false, true, true, false, false));
        assertEquals(-1, DirectNetwork.scoreNetwork(false, false, false, false, true, false));
    }

    @Test public void ranksPhysicalTransportsAndValidation() {
        int ethValid = DirectNetwork.scoreNetwork(true, true, true, true, false, false);
        int eth = DirectNetwork.scoreNetwork(true, true, false, true, false, false);
        int wifiValid = DirectNetwork.scoreNetwork(true, true, true, false, true, false);
        int wifi = DirectNetwork.scoreNetwork(true, true, false, false, true, false);
        int cellValid = DirectNetwork.scoreNetwork(true, true, true, false, false, true);
        int cell = DirectNetwork.scoreNetwork(true, true, false, false, false, true);
        int other = DirectNetwork.scoreNetwork(true, true, false, false, false, false);

        assertTrue(ethValid > eth);
        assertTrue(eth > wifiValid);
        assertTrue(wifiValid > wifi);
        assertTrue(wifi > cellValid);
        assertTrue(cellValid > cell);
        assertTrue(cell > other);
        assertTrue(other > 0);
    }
}
