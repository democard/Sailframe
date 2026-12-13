package dev.sailframe.remote.engine;

import android.content.Context;
import android.content.ContextWrapper;

import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;

import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.KeyStore;
import java.util.Base64;

import static org.junit.Assert.*;

public final class SavedAccessTest {
    private static final String HOST = "wss://test.invalid/Desk";
    private static final String ID = "000000001";
    private static final byte[] SAMPLE = "合成数据-🧪".getBytes(StandardCharsets.UTF_8);
    private Context context;
    private KeyStore keys;
    private String alias;
    private SavedAccess access;

    @Before public void isolate() throws Exception {
        Context target = InstrumentationRegistry.getInstrumentation().getTargetContext();
        String namespace = "test.savedAccess." + System.nanoTime();
        context = new ContextWrapper(target) {
            @Override public String getPackageName() { return namespace; }
        };
        keys = KeyStore.getInstance("AndroidKeyStore");
        keys.load(null);
        alias = namespace + ".saved-access.v1";
        access = new SavedAccess(context, HOST, 9000, ID);
    }

    @After public void cleanUp() throws Exception {
        if (keys != null && alias != null && keys.containsAlias(alias)) keys.deleteEntry(alias);
    }

    @Test public void freshEncryptionAndNonExportableKey() throws Exception {
        String first = access.seal(SAMPLE);
        String second = access.seal(SAMPLE);
        assertNotEquals(first, second);
        assertArrayEquals(SAMPLE, new SavedAccess(context, "wss://TEST.INVALID/Desk", 9000, ID).open(first));
        assertArrayEquals(SAMPLE, access.open(second));
        assertNull(keys.getKey(alias, null).getEncoded());
        assertFalse(keys.containsAlias(context.getPackageName() + ".registrations.v1"));
    }

    @Test public void changingServerPortRouteOrDeviceFailsAuthentication() throws Exception {
        String saved = access.seal(SAMPLE);
        for (SavedAccess other : new SavedAccess[] {
                new SavedAccess(context, "wss://other.invalid/Desk", 9000, ID),
                new SavedAccess(context, "wss://test.invalid/desk", 9000, ID),
                new SavedAccess(context, HOST, 9001, ID),
                new SavedAccess(context, HOST, 9000, "000000002")}) {
            assertThrows(GeneralSecurityException.class, () -> other.open(saved));
        }
    }

    @Test public void transientFailuresPreserveTheSavedRecord() {
        assertFalse(SavedAccess.invalidated(new java.io.IOException("temporary")));
        assertFalse(SavedAccess.invalidated(new java.security.ProviderException("temporary")));
        assertFalse(SavedAccess.invalidated(new java.security.KeyStoreException("temporary")));
        assertTrue(SavedAccess.invalidated(
                new android.security.keystore.KeyPermanentlyInvalidatedException()));
    }

    private void assertInvalid(String saved) {
        Exception error = assertThrows(GeneralSecurityException.class, () -> access.open(saved));
        assertTrue(error.getClass().getName(), SavedAccess.invalidated(error));
    }

    @Test public void refusesTamperedOrTruncatedValues() throws Exception {
        byte[] data = Base64.getDecoder().decode(access.seal(SAMPLE));
        data[data.length - 1] ^= 1;
        String damaged = Base64.getEncoder().encodeToString(data);
        assertInvalid(damaged);
        assertInvalid("AA==");
        assertInvalid("!");
    }

    @Test public void openingCannotRegenerateALostKey() throws Exception {
        String saved = access.seal(SAMPLE);
        keys.deleteEntry(alias);
        assertInvalid(saved);
        assertFalse(keys.containsAlias(alias));
    }
}
