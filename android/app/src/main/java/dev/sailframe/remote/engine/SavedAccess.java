package dev.sailframe.remote.engine;

import android.content.Context;
import android.security.keystore.KeyPermanentlyInvalidatedException;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Base64;
import javax.crypto.AEADBadTagException;

/** The caller owns the clear byte arrays and decides when to persist a successful login. */
public final class SavedAccess {
    private final LocalCipher cipher;
    private final byte[] binding;

    SavedAccess(Context context, String host, int port, String deviceId) {
        cipher = new LocalCipher(context.getPackageName() + ".saved-access.v1");
        String scope = LocalIdentity.serverScope(host, port);
        binding = (scope + '\0' + deviceId).getBytes(StandardCharsets.UTF_8);
    }

    String seal(byte[] secret) throws Exception {
        if (secret.length == 0) throw new IllegalArgumentException("Empty password");
        return Base64.getEncoder().encodeToString(cipher.seal(secret, binding));
    }

    // A provider or storage error is not proof the saved password has expired.
    static boolean invalidated(Exception failure) {
        return failure instanceof LocalCipher.InvalidRecord
                || failure instanceof AEADBadTagException
                || failure instanceof KeyPermanentlyInvalidatedException;
    }

    /** Returns true iff {@code sealed} decrypts cleanly for the exact endpoint and device ID. */
    public static boolean matches(Context context, String host, int port, String deviceId, String sealed) {
        if (context == null || host == null || host.isEmpty() || port < 1 || port > 65535
                || deviceId == null || deviceId.isEmpty() || sealed == null || sealed.isEmpty()) {
            return false;
        }
        byte[] clear = null;
        try {
            clear = new SavedAccess(context, host, port, deviceId).open(sealed);
            return clear.length > 0;
        } catch (Exception ignored) {
            return false;
        } finally {
            if (clear != null) Arrays.fill(clear, (byte) 0);
        }
    }

    byte[] open(String sealed) throws Exception {
        byte[] data;
        try {
            data = Base64.getDecoder().decode(sealed);
        } catch (IllegalArgumentException invalid) {
            throw new LocalCipher.InvalidRecord("Invalid access record");
        }
        return cipher.open(data, binding);
    }
}
