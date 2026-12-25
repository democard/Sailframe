package dev.sailframe.remote;

import static org.junit.Assert.*;
import org.junit.Test;

public final class ServerProfilesTest {
    @Test public void builtInsFollowBuildConfig() {
        int expected = (BuildConfig.DEFAULT_HOST.isEmpty() ? 0 : 1)
                + (BuildConfig.SECONDARY_HOST.isEmpty() ? 0 : 1);
        assertEquals(expected, ServerProfiles.builtIns().size());
        if (expected == 0) {
            assertNull(ServerProfiles.byId("primary"));
            assertNull(ServerProfiles.byId("secondary"));
        }
        for (ServerProfile profile : ServerProfiles.builtIns()) {
            assertTrue(profile.builtin);
            assertTrue(profile.caPin.isEmpty() || ServerProfile.isValidCaPin(profile.caPin));
            assertEquals(profile.caPin.isEmpty()
                    ? ServerProfile.TrustMode.SYSTEM : ServerProfile.TrustMode.PRIVATE_CA,
                    profile.trustMode);
        }
    }

    @Test public void invalidTrustConfigurationsAreRejected() {
        String validPin = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=";
        assertTrue(ServerProfile.isValidCaPin(validPin));
        assertFalse(ServerProfile.isValidCaPin("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="));
        assertFalse(ServerProfile.isValidCaPin("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB="));
        assertThrows(IllegalArgumentException.class, () -> new ServerProfile(
                "custom", "Invalid", "test.invalid", 9090,
                ServerProfile.TrustMode.PRIVATE_CA, ""));
        assertThrows(IllegalArgumentException.class, () -> new ServerProfile(
                "custom", "Invalid", "test.invalid", 9090,
                ServerProfile.TrustMode.SYSTEM, "unexpected"));
        assertThrows(IllegalArgumentException.class, () -> new ServerProfile(
                "custom", "Invalid", "test.invalid", 9090,
                ServerProfile.TrustMode.PRIVATE_CA, "not-a-sha256-pin"));
    }
}