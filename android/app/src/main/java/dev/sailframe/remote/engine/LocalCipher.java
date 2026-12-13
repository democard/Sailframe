package dev.sailframe.remote.engine;

import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;

import java.nio.ByteBuffer;
import java.security.GeneralSecurityException;
import java.security.Key;
import java.security.KeyStore;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

/** Android Keystore envelope: a fresh 12-byte IV followed by ciphertext and its GCM tag. */
final class LocalCipher {
    private static final String PROVIDER = "AndroidKeyStore";
    private static final String CIPHER = "AES/GCM/NoPadding";
    private static final int IV_SIZE = 12;
    private static final int TAG_BITS = 128;

    static final class InvalidRecord extends GeneralSecurityException {
        InvalidRecord(String message) {
            super(message);
        }
    }

    private final String alias;

    LocalCipher(String alias) {
        this.alias = alias;
    }

    byte[] seal(byte[] clear, byte[] aad) throws Exception {
        Cipher cipher = Cipher.getInstance(CIPHER);
        cipher.init(Cipher.ENCRYPT_MODE, key(true));
        byte[] iv = cipher.getIV();
        if (iv.length != IV_SIZE) throw new GeneralSecurityException("Unexpected GCM IV");
        if (aad != null) cipher.updateAAD(aad);
        byte[] encrypted = cipher.doFinal(clear);
        return ByteBuffer.allocate(IV_SIZE + encrypted.length).put(iv).put(encrypted).array();
    }

    byte[] open(byte[] data, byte[] aad) throws Exception {
        if (data.length <= IV_SIZE + TAG_BITS / 8) throw new InvalidRecord("Truncated record");
        Cipher cipher = Cipher.getInstance(CIPHER);
        cipher.init(Cipher.DECRYPT_MODE, key(false), new GCMParameterSpec(TAG_BITS, data, 0, IV_SIZE));
        if (aad != null) cipher.updateAAD(aad);
        return cipher.doFinal(data, IV_SIZE, data.length - IV_SIZE);
    }

    private SecretKey key(boolean create) throws Exception {
        KeyStore store = KeyStore.getInstance(PROVIDER);
        store.load(null);
        Key existing = store.getKey(alias, null);
        if (existing instanceof SecretKey secretKey) return secretKey;
        if (store.containsAlias(alias)) throw new GeneralSecurityException("Local key unavailable");
        if (!create) throw new InvalidRecord("Missing local key");
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, PROVIDER);
        generator.init(new KeyGenParameterSpec.Builder(alias,
                KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setKeySize(256)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .build());
        return generator.generateKey();
    }
}
