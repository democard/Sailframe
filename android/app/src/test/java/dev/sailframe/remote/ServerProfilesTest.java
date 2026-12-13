package dev.sailframe.remote;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public final class ServerProfilesTest {
    @Test public void builtInsKeepServerIdentityAndTrustPoliciesSeparate() {
        assertEquals(2, ServerProfiles.builtIns().size());
        assertEquals("primary", ServerProfiles.PRIMARY.id);
        assertEquals("secondary", ServerProfiles.SECONDARY.id);
        assertTrue(ServerProfiles.PRIMARY.host.equals("signal.example.com")
                || (!BuildConfig.DEFAULT_HOST.isEmpty()
                && ServerProfiles.PRIMARY.host.equals(BuildConfig.DEFAULT_HOST)));
        assertTrue(ServerProfiles.PRIMARY.port >= 1 && ServerProfiles.PRIMARY.port <= 65535);
        assertTrue(ServerProfiles.SECONDARY.host.equals("backup.example.com")
                || (!BuildConfig.SECONDARY_HOST.isEmpty()
                && ServerProfiles.SECONDARY.host.equals(BuildConfig.SECONDARY_HOST)));
        assertTrue(ServerProfiles.SECONDARY.port >= 1 && ServerProfiles.SECONDARY.port <= 65535);
        assertFalse(ServerProfiles.PRIMARY.address().equalsIgnoreCase(
                ServerProfiles.SECONDARY.address()));
        assertEquals(BuildConfig.SERVER_CA_PIN.isEmpty(),
                ServerProfiles.PRIMARY.trustMode == ServerProfile.TrustMode.SYSTEM);
        assertTrue(ServerProfiles.PRIMARY.caPin.isEmpty()
                || ServerProfiles.PRIMARY.caPin.matches("[A-Za-z0-9+/]{43}="));
        assertEquals(BuildConfig.SECONDARY_CA_PIN.isEmpty(),
                ServerProfiles.SECONDARY.trustMode == ServerProfile.TrustMode.SYSTEM);
        assertTrue(ServerProfiles.SECONDARY.caPin.isEmpty()
                || ServerProfiles.SECONDARY.caPin.matches("[A-Za-z0-9+/]{43}="));
    }

    @Test public void profileRejectsPinsThatWouldWeakenOrBreakTrust() {
        assertThrows(IllegalArgumentException.class, () -> new ServerProfile(
                "test", "test", "example.invalid", 9090,
                ServerProfile.TrustMode.PRIVATE_CA, ""));
        assertThrows(IllegalArgumentException.class, () -> new ServerProfile(
                "test", "test", "example.invalid", 9090,
                ServerProfile.TrustMode.SYSTEM, "unexpected"));
        assertThrows(IllegalArgumentException.class, () -> new ServerProfile(
                "test", "test", "example.invalid", 9090,
                ServerProfile.TrustMode.PRIVATE_CA, "not-a-sha256-pin"));
    }
}
