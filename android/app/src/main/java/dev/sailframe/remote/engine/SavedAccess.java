package dev.sailframe.remote.engine;

import android.content.Context;
import android.security.keystore.KeyPermanentlyInvalidatedException;

import java.nio.charset.StandardCharsets;
import java.util.Base64;
import javax.crypto.AEADBadTagException;

/** The caller owns the clear byte arrays and decides when to persist a successful login. */
final class SavedAccess {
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
