package dev.sailframe.remote.engine;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

import android.content.Context;
import android.content.ContextWrapper;
import androidx.test.platform.app.InstrumentationRegistry;
import dev.sailframe.remote.BuildConfig;
import java.io.File;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.KeyStore;
import java.security.cert.Certificate;
import java.security.cert.CertificateFactory;
import java.util.Collection;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.TrustManagerFactory;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;

public final class SignalTrustTest {
    private Context context;
    private Path temp;

    @Before public void isolate() throws Exception {
        Context app = InstrumentationRegistry.getInstrumentation().getTargetContext();
        temp = Files.createTempDirectory(app.getCacheDir().toPath(), "roots-");
        context = new ContextWrapper(app) {
            @Override public File getNoBackupFilesDir() { return temp.toFile(); }
        };
    }

    @After public void cleanup() throws Exception {
        Files.deleteIfExists(temp.resolve("android-roots.pem"));
        Files.deleteIfExists(temp);
    }

    private Collection<? extends Certificate> anchors(String host, int port) throws Exception {
        File bundle = new File(SignalTrust.export(context, host, port));
        assertEquals(temp, bundle.getParentFile().toPath());
        try (var stream = Files.newInputStream(bundle.toPath())) {
            return CertificateFactory.getInstance("X.509").generateCertificates(stream);
        }
    }

    @Test public void publicEndpointsUseSystemRoots() throws Exception {
        assertTrue(anchors("test.invalid", 443).size() > 1);
    }

    @Test public void missingPrivateRootFailsClosed() throws Exception {
        KeyStore empty = KeyStore.getInstance(KeyStore.getDefaultType());
        empty.load(null);
        String missing = java.util.Base64.getEncoder().encodeToString(new byte[32]);
        assertThrows(SignalTrust.MissingAnchor.class, () -> SignalTrust.findAnchor(empty, missing));
    }

    @Test public void privateRootIsRestrictedToConfiguredHostAndPort() throws Exception {
        assumeTrue(!BuildConfig.SERVER_CA_PIN.isEmpty());
        String host = BuildConfig.DEFAULT_HOST;
        int port = BuildConfig.DEFAULT_PORT;
        var privateRoots = anchors(host, port);
        assertEquals(1, privateRoots.size());
        Certificate approved = privateRoots.iterator().next();
        assertFalse(anchors("other.invalid", port).contains(approved));
        assertFalse(anchors(host, port == 443 ? 6443 : 443).contains(approved));
    }

    /** Opt in explicitly. TLS only: no WebSocket upgrade, device registration or remote access. */
    @Test public void verifyConfiguredServerTls() throws Exception {
        assumeTrue("true".equals(InstrumentationRegistry.getArguments().getString("verifyServerTls")));
        String host = BuildConfig.DEFAULT_HOST;
        int port = BuildConfig.DEFAULT_PORT;
        assertFalse(BuildConfig.SERVER_CA_PIN.isEmpty());

        KeyStore trust = KeyStore.getInstance(KeyStore.getDefaultType());
        trust.load(null);
        trust.setCertificateEntry("server-ca", anchors(host, port).iterator().next());
        var managers = TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm());
        managers.init(trust);
        SSLContext tls = SSLContext.getInstance("TLS");
        tls.init(null, managers.getTrustManagers(), null);
        try (Socket tcp = new Socket()) {
            tcp.connect(new InetSocketAddress(host, port), 6000);
            try (SSLSocket socket = (SSLSocket)tls.getSocketFactory().createSocket(tcp, host, port, true)) {
                socket.setSoTimeout(6000);
                var options = socket.getSSLParameters();
                options.setEndpointIdentificationAlgorithm("HTTPS");
                socket.setSSLParameters(options);
                socket.startHandshake();
                assertTrue(socket.getSession().isValid());
            }
        }
    }
}
