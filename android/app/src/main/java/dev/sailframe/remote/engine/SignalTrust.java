package dev.sailframe.remote.engine;

import android.content.Context;
import dev.sailframe.remote.BuildConfig;
import dev.sailframe.remote.ServerProfile;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.GeneralSecurityException;
import java.security.KeyStore;
import java.security.MessageDigest;
import java.security.cert.X509Certificate;
import java.util.ArrayList;
import java.util.Base64;
import java.util.Collections;
import java.util.List;
import javax.net.ssl.TrustManagerFactory;
import javax.net.ssl.X509TrustManager;

/** Select trust anchors before opening the signalling connection, never from a peer's chain. */
final class SignalTrust {
    private SignalTrust() {}

    static final class MissingAnchor extends GeneralSecurityException {}

    // MiniRTC reads SSL_CERT_FILE. The RTC worker serializes export, peer use and teardown.
    static String export(Context context, String host, int port) throws Exception {
        String pin = !BuildConfig.SERVER_CA_PIN.isEmpty() && port == BuildConfig.DEFAULT_PORT
                && BuildConfig.DEFAULT_HOST.equalsIgnoreCase(host) ? BuildConfig.SERVER_CA_PIN : "";
        return export(context, host, port, pin);
    }

    static String export(Context context, ServerProfile profile) throws Exception {
        return export(context, profile.host, profile.port,
                profile.trustMode == ServerProfile.TrustMode.PRIVATE_CA ? profile.caPin : "");
    }

    private static String export(Context context, String host, int port, String pin) throws Exception {
        List<X509Certificate> anchors = roots(pin);
        if (anchors.isEmpty()) throw new GeneralSecurityException("Empty Android trust store");
        Base64.Encoder pem = Base64.getMimeEncoder(64, new byte[]{'\n'});
        StringBuilder bundle = new StringBuilder();
        for (X509Certificate root : anchors) {
            bundle.append("-----BEGIN CERTIFICATE-----\n")
                  .append(pem.encodeToString(root.getEncoded()))
                  .append("\n-----END CERTIFICATE-----\n");
        }
        Path path = context.getNoBackupFilesDir().toPath().resolve("android-roots.pem");
        Files.write(path, bundle.toString().getBytes(StandardCharsets.US_ASCII));
        return path.toString();
    }

    private static List<X509Certificate> roots(String pin) throws Exception {
        if (!pin.isEmpty()) {
            KeyStore installed = KeyStore.getInstance("AndroidCAStore");
            installed.load(null);
            return Collections.singletonList(findAnchor(installed, pin));
        }

        TrustManagerFactory factory = TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm());
        factory.init((KeyStore) null);
        List<X509Certificate> roots = new ArrayList<>();
        for (var manager : factory.getTrustManagers()) {
            if (manager instanceof X509TrustManager x509) {
                Collections.addAll(roots, x509.getAcceptedIssuers());
            }
        }
        return roots;
    }

    // A certificate with the same name is not sufficient. Removing the CA from Android
    // must also remove trust in the app; a missing pin never falls back to other roots.
    static X509Certificate findAnchor(KeyStore installed, String pin) throws Exception {
        byte[] expected = Base64.getDecoder().decode(pin);
        MessageDigest sha256 = MessageDigest.getInstance("SHA-256");
        var aliases = installed.aliases();
        while (aliases.hasMoreElements()) {
            var cert = installed.getCertificate(aliases.nextElement());
            if (!(cert instanceof X509Certificate root) || root.getBasicConstraints() < 0) continue;
            if (MessageDigest.isEqual(expected, sha256.digest(root.getEncoded()))) {
                root.checkValidity();
                return root;
            }
        }
        throw new MissingAnchor();
    }
}
