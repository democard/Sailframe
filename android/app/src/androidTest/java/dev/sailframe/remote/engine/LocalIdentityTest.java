package dev.sailframe.remote.engine;

import android.content.Context;
import android.content.ContextWrapper;

import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.GeneralSecurityException;
import java.security.KeyStore;
import java.security.Signature;
import java.security.cert.Certificate;
import java.security.interfaces.ECPublicKey;
import java.nio.charset.StandardCharsets;
import java.util.Base64;

import static org.junit.Assert.*;

public final class LocalIdentityTest {
    private File temp;
    private Context context;
    private KeyStore keys;
    private String alias;
    private String deviceAlias;

    @Before public void isolate() throws Exception {
        Context target = InstrumentationRegistry.getInstrumentation().getTargetContext();
        temp = Files.createTempDirectory(target.getCacheDir().toPath(), "vault-test-").toFile();
        context = new ContextWrapper(target) {
            @Override public File getNoBackupFilesDir() { return temp; }
            @Override public String getPackageName() { return "test." + temp.getName(); }
        };
        keys = KeyStore.getInstance("AndroidKeyStore");
        keys.load(null);
        alias = context.getPackageName() + ".registrations.v1";
        deviceAlias = context.getPackageName() + ".device-trust.v1";
    }

    @After public void cleanUp() throws Exception {
        if (keys != null && alias != null && keys.containsAlias(alias)) keys.deleteEntry(alias);
        if (keys != null && deviceAlias != null && keys.containsAlias(deviceAlias)) keys.deleteEntry(deviceAlias);
        if (temp != null) {
            Files.deleteIfExists(temp.toPath().resolve("registrations.v1"));
            Files.deleteIfExists(temp.toPath());
        }
    }

    @Test public void registrationsStayBoundToHostPortAndCaseSensitiveRoute() throws Exception {
        LocalIdentity a = new LocalIdentity(context, "test.invalid/A", 9000);
        LocalIdentity b = new LocalIdentity(context, "test.invalid/A", 9001);
        assertEquals("", a.load());
        a.save("sample-1");
        assertEquals("", b.load());
        assertEquals("", new LocalIdentity(context, "test.invalid/a", 9000).load());
        assertEquals("", new LocalIdentity(context, "other.invalid/A", 9000).load());
        b.save("sample-2");
        a.save("replacement");
        assertEquals("replacement", new LocalIdentity(context, "TEST.INVALID/A", 9000).load());
        assertEquals("sample-2", b.load());
        byte[] data = Files.readAllBytes(temp.toPath().resolve("registrations.v1"));
        assertFalse(new String(data, StandardCharsets.ISO_8859_1).contains("replacement"));
        assertNull(keys.getKey(alias, null).getEncoded());
    }

    @Test public void corruptedRecordCannotBeReadOrSilentlyReplaced() throws Exception {
        LocalIdentity local = new LocalIdentity(context, "test.invalid", 9000);
        local.save("placeholder");
        File file = new File(temp, "registrations.v1");
        byte[] data = Files.readAllBytes(file.toPath());
        data[data.length - 1] ^= 1;
        Files.write(file.toPath(), data);
        assertThrows(GeneralSecurityException.class, local::load);
        assertThrows(GeneralSecurityException.class, () -> local.save("replacement"));
        assertArrayEquals(data, Files.readAllBytes(file.toPath()));
    }

    @Test public void losingTheKeyDoesNotRegenerateARegistration() throws Exception {
        LocalIdentity local = new LocalIdentity(context, "test.invalid", 9000);
        local.save("placeholder");
        keys.deleteEntry(alias);
        assertThrows(GeneralSecurityException.class, local::load);
        assertFalse(keys.containsAlias(alias));
    }

    @Test public void deviceIdentityPersistsAndSignsFreshChallenges() throws Exception {
        LocalIdentity first = new LocalIdentity(context, "test.invalid", 9000);
        LocalIdentity second = new LocalIdentity(context, "other.invalid", 9001);
        String encoded = first.devicePublicKey();
        assertEquals(encoded, second.devicePublicKey());
        byte[] coordinates = Base64.getDecoder().decode(encoded);
        assertEquals(64, coordinates.length);
        assertNull(keys.getKey(deviceAlias, null).getEncoded());
        Certificate certificate = keys.getCertificate(deviceAlias);
        assertNotNull(certificate);
        assertTrue(certificate.getPublicKey() instanceof ECPublicKey);
        assertArrayEquals(coordinates, encodePoint((ECPublicKey) certificate.getPublicKey()));

        String transcript = Payloads.deviceTrustMessage("000000001", "C-000000002", "fresh-nonce", encoded);
        byte[] signature = first.signDeviceTrust(transcript);
        Signature verifier = Signature.getInstance("SHA256withECDSA");
        verifier.initVerify(certificate.getPublicKey());
        verifier.update(transcript.getBytes(StandardCharsets.UTF_8));
        assertTrue(verifier.verify(signature));
        assertNotEquals(transcript, Payloads.deviceTrustMessage(
                "000000001", "C-000000002", "different-nonce", encoded));
    }

    private static byte[] encodePoint(ECPublicKey key) {
        byte[] point = new byte[64];
        coordinate(key.getW().getAffineX(), point, 0);
        coordinate(key.getW().getAffineY(), point, 32);
        return point;
    }

    private static void coordinate(java.math.BigInteger value, byte[] output, int offset) {
        byte[] bytes = value.toByteArray();
        int start = bytes.length > 32 && bytes[0] == 0 ? 1 : 0;
        int length = bytes.length - start;
        System.arraycopy(bytes, start, output, offset + 32 - length, length);
    }

}
