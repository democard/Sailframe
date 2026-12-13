package dev.sailframe.remote.engine;

import android.content.Context;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;

import org.json.JSONObject;

import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.math.BigInteger;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.Signature;
import java.security.cert.Certificate;
import java.security.interfaces.ECPublicKey;
import java.security.spec.ECGenParameterSpec;
import java.util.Arrays;
import java.util.Base64;
import java.util.Locale;

/** Install-local signalling identities. Called only on the serial RTC worker. */
final class LocalIdentity {
    private static final String DEVICE_KEY_SUFFIX = ".device-trust.v1";
    private final Path file;
    private final LocalCipher cipher;
    private final String scope;
    private final String keyAlias;

    LocalIdentity(Context context, String host, int port) {
        file = context.getNoBackupFilesDir().toPath().resolve("registrations.v1");
        cipher = new LocalCipher(context.getPackageName() + ".registrations.v1");
        keyAlias = context.getPackageName() + DEVICE_KEY_SUFFIX;
        scope = serverScope(host, port);
    }

    static String serverScope(String host, int port) {
        // DNS is case-insensitive, but a reverse proxy's signalling path may not be.
        int scheme = host.indexOf("://");
        int slash = host.indexOf('/', scheme < 0 ? 0 : scheme + 3);
        String authority = slash < 0 ? host : host.substring(0, slash);
        String route = slash < 0 ? "" : host.substring(slash);
        return port + ":" + authority.toLowerCase(Locale.ROOT) + route;
    }

    String load() throws Exception {
        JSONObject identities = read();
        return identities.has(scope) ? identities.getString(scope) : "";
    }

    void save(String identity) throws Exception {
        if (identity == null || identity.isEmpty()) throw new IllegalArgumentException("Empty registration");
        JSONObject identities = read();
        if (identity.equals(identities.optString(scope))) return;
        identities.put(scope, identity);

        // The server scopes and values share one authentication tag. Only the local
        // signalling registration goes here; a remote user's password never does.
        byte[] clear = identities.toString().getBytes(StandardCharsets.UTF_8);
        try {
            replace(file, cipher.seal(clear, null));
        } finally {
            Arrays.fill(clear, (byte) 0);
        }
    }

    /** Stable per-install P-256 key; the private half never leaves Android Keystore. */
    String devicePublicKey() throws Exception {
        KeyPair pair = deviceKeyPair();
        if (!(pair.getPublic() instanceof ECPublicKey publicKey))
            throw new java.security.GeneralSecurityException("Unexpected device key type");
        byte[] point = new byte[64];
        coordinate(publicKey.getW().getAffineX(), point, 0);
        coordinate(publicKey.getW().getAffineY(), point, 32);
        return Base64.getEncoder().encodeToString(point);
    }

    byte[] signDeviceTrust(String message) throws Exception {
        Signature signature = Signature.getInstance("SHA256withECDSA");
        signature.initSign(deviceKeyPair().getPrivate());
        signature.update(message.getBytes(StandardCharsets.UTF_8));
        return signature.sign();
    }

    private KeyPair deviceKeyPair() throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        if (store.containsAlias(keyAlias)) {
            Certificate certificate = store.getCertificate(keyAlias);
            java.security.Key privateKey = store.getKey(keyAlias, null);
            if (certificate == null || privateKey == null ||
                    !(certificate.getPublicKey() instanceof ECPublicKey) ||
                    !(privateKey instanceof java.security.PrivateKey))
                throw new java.security.GeneralSecurityException("Device identity key unavailable");
            return new KeyPair(certificate.getPublicKey(), (java.security.PrivateKey) privateKey);
        }
        KeyPairGenerator generator = KeyPairGenerator.getInstance("EC", "AndroidKeyStore");
        generator.initialize(new KeyGenParameterSpec.Builder(keyAlias, KeyProperties.PURPOSE_SIGN)
                .setAlgorithmParameterSpec(new ECGenParameterSpec("secp256r1"))
                .setDigests(KeyProperties.DIGEST_SHA256)
                .build());
        return generator.generateKeyPair();
    }

    private static void coordinate(BigInteger value, byte[] output, int offset) {
        byte[] bytes = value.toByteArray();
        int start = bytes.length > 32 && bytes[0] == 0 ? 1 : 0;
        int length = bytes.length - start;
        if (length > 32) throw new IllegalArgumentException("Invalid P-256 coordinate");
        System.arraycopy(bytes, start, output, offset + 32 - length, length);
    }

    private JSONObject read() throws Exception {
        if (Files.notExists(file)) return new JSONObject();
        byte[] clear = cipher.open(Files.readAllBytes(file), null);
        try {
            return new JSONObject(new String(clear, StandardCharsets.UTF_8));
        } finally {
            Arrays.fill(clear, (byte) 0);
        }
    }

    private static void replace(Path destination, byte[] bytes) throws Exception {
        Path temp = Files.createTempFile(destination.getParent(), "write-", ".tmp");
        try {
            try (FileOutputStream out = new FileOutputStream(temp.toFile())) {
                out.write(bytes);
                out.getFD().sync();
            }
            Files.move(temp, destination, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        } finally {
            Files.deleteIfExists(temp);
        }
    }
}
