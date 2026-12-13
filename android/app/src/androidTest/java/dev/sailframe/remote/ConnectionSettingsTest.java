package dev.sailframe.remote;

import static org.junit.Assert.*;

import android.content.Context;
import android.content.ContextWrapper;
import android.content.SharedPreferences;
import androidx.test.platform.app.InstrumentationRegistry;
import org.junit.Test;

public class ConnectionSettingsTest {
    @Test public void preservesPerServerCredentialsAcrossServerSwitches() {
        Context app = InstrumentationRegistry.getInstrumentation().getTargetContext();
        String name = "profile-test-" + System.nanoTime();
        Context isolated = new ContextWrapper(app) {
            @Override public SharedPreferences getSharedPreferences(String key, int mode) {
                return app.getSharedPreferences(name, mode);
            }
        };
        try {
            ConnectionSettings prefs = new ConnectionSettings(isolated);
            assertTrue(prefs.server("test.invalid", 9000));
            assertFalse(prefs.server("test.invalid", 9000));
            assertEquals("test.invalid", prefs.profile().host);
            assertEquals("custom", prefs.profile().id);
            assertEquals(VideoPreference.DEFAULT, prefs.videoPreference());
            prefs.rememberConnection("000000001", "synthetic-token");
            prefs.picture(2, 144, VideoPreference.MAINTAIN_RESOLUTION);

            ConnectionSettings next = new ConnectionSettings(isolated);
            assertEquals("000000001", next.recent());
            assertEquals("synthetic-token", next.access("000000001"));
            assertEquals("", next.access("000000002"));
            assertEquals(2, next.quality());
            assertEquals(144, next.fps());
            assertEquals(VideoPreference.MAINTAIN_RESOLUTION, next.videoPreference());
            next.forgetAccess("000000001");
            assertEquals("000000001", next.recent());
            assertEquals("", next.access("000000001"));

            next.rememberConnection("000000001", "synthetic-token");
            assertTrue(next.server("test.invalid", 9001));
            assertFalse(next.server("test.invalid", 9001));
            assertEquals("", next.recent());
            assertEquals("", next.access("000000001"));
            assertEquals(2, next.quality());
            assertEquals(144, next.fps());
            assertEquals(VideoPreference.MAINTAIN_RESOLUTION, next.videoPreference());

            assertTrue(next.selectServer(ServerProfiles.PRIMARY));
            assertFalse(next.selectServer(ServerProfiles.PRIMARY));
            assertEquals("primary", next.profile().id);
            next.rememberConnection("111111111", "primary-token");

            assertTrue(next.selectServer(ServerProfiles.SECONDARY));
            assertEquals(ServerProfiles.SECONDARY.host, next.host());
            assertEquals(ServerProfiles.SECONDARY.port, next.port());
            assertEquals(ServerProfiles.SECONDARY.trustMode, next.profile().trustMode);
            assertEquals("", next.recent());
            assertEquals("", next.access("111111111"));

            next.rememberConnection("222222222", "secondary-token");
            assertEquals("222222222", next.recent());
            assertEquals("secondary-token", next.access("222222222"));

            assertTrue(next.selectServer(ServerProfiles.PRIMARY));
            assertEquals("111111111", next.recent());
            assertEquals("primary-token", next.access("111111111"));

            assertTrue(next.selectServer(ServerProfiles.SECONDARY));
            assertEquals("222222222", next.recent());
            assertEquals("secondary-token", next.access("222222222"));

            next.forgetRecent();
            assertEquals("", next.recent());
            assertEquals("", next.access("222222222"));

            assertTrue(next.selectServer(ServerProfiles.PRIMARY));
            assertEquals("111111111", next.recent());
            assertEquals("primary-token", next.access("111111111"));
        } finally {
            app.deleteSharedPreferences(name);
        }
    }

    @Test public void migratesLegacyCredentialsWithoutLosingThemOnUpgrade() {
        Context app = InstrumentationRegistry.getInstrumentation().getTargetContext();
        String name = "legacy-test-" + System.nanoTime();
        Context isolated = new ContextWrapper(app) {
            @Override public SharedPreferences getSharedPreferences(String key, int mode) {
                return app.getSharedPreferences(name, mode);
            }
        };
        try {
            app.getSharedPreferences(name, Context.MODE_PRIVATE).edit()
                    .putString("recent", "333333333")
                    .putString("access", "legacy-token")
                    .apply();
            ConnectionSettings prefs = new ConnectionSettings(isolated);
            assertEquals("primary", prefs.profile().id);
            assertEquals("333333333", prefs.recent());
            assertEquals("legacy-token", prefs.access("333333333"));

            assertTrue(prefs.selectServer(ServerProfiles.SECONDARY));
            assertEquals("", prefs.recent());
            assertEquals("", prefs.access("333333333"));

            assertTrue(prefs.selectServer(ServerProfiles.PRIMARY));
            assertEquals("333333333", prefs.recent());
            assertEquals("legacy-token", prefs.access("333333333"));
        } finally {
            app.deleteSharedPreferences(name);
        }
    }
}
