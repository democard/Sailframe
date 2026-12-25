package dev.sailframe.remote;

import static org.junit.Assert.*;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.SharedPreferences;
import androidx.test.platform.app.InstrumentationRegistry;
import org.junit.Test;

public final class ConnectionSettingsTest {
    @Test public void customServersAndPreferencesAreScopedAndPersisted() {
        Context app = InstrumentationRegistry.getInstrumentation().getTargetContext();
        String name = "connection-test-" + System.nanoTime();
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

            ServerProfile second = next.upsertCustomServer(null, "Second", "backup.invalid", 9443, "");
            next.rememberConnection("222222222", "secondary-token");
            assertEquals("222222222", next.recent());
            assertEquals("secondary-token", next.access("222222222"));

            ServerProfile first = next.customProfiles().get(0);
            assertTrue(next.selectServer(first));
            assertEquals("", next.recent());
            assertTrue(next.selectServer(second));
            assertEquals("222222222", next.recent());
            assertEquals("secondary-token", next.access("222222222"));

            assertTrue(next.removeCustomServer(second.id));
            assertEquals(first.id, next.profile().id);
        } finally {
            app.deleteSharedPreferences(name);
        }
    }

    @Test public void importsSharedServersJsonSchema() {
        Context app = InstrumentationRegistry.getInstrumentation().getTargetContext();
        String name = "import-test-" + System.nanoTime();
        Context isolated = new ContextWrapper(app) {
            @Override public SharedPreferences getSharedPreferences(String key, int mode) {
                return app.getSharedPreferences(name, mode);
            }
        };
        try {
            ConnectionSettings prefs = new ConnectionSettings(isolated);
            String json = "{\"version\":1,\"selected\":\"srv-2\",\"custom\":["
                    + "{\"id\":\"srv-1\",\"name\":\"One\",\"host\":\"one.invalid\",\"port\":9090,\"root_pin\":\"\"},"
                    + "{\"id\":\"srv-2\",\"name\":\"Two\",\"host\":\"two.invalid\",\"port\":9443,\"root_pin\":\"\"}"
                    + "]}";
            assertEquals(2, prefs.importServersJson(json));
            assertEquals("two.invalid", prefs.host());
            assertEquals(9443, prefs.port());
            assertEquals(2, prefs.customProfiles().size());
        } finally {
            app.deleteSharedPreferences(name);
        }
    }
}