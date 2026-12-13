package dev.sailframe.remote.engine;

import android.content.Context;
import android.content.ContextWrapper;
import android.graphics.PixelFormat;
import android.media.ImageReader;
import android.os.Build;
import android.os.Looper;

import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.Test;

import java.io.File;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.file.Files;
import java.security.KeyStore;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

/** Real JNI startup without a server, account, stored settings, or external network. */
public final class LinkLoopbackTest {
    @Test public void startsTlsAndReopensSavedAccessAcrossFreshLinks() throws Exception {
        Context app = InstrumentationRegistry.getInstrumentation().getTargetContext();
        assumeTrue(!app.getPackageName().endsWith(".studio"));
        assumeTrue("arm64-v8a".equals(Build.SUPPORTED_ABIS[0]));
        File temp = Files.createTempDirectory(app.getCacheDir().toPath(), "link-test-").toFile();
        Context isolated = new ContextWrapper(app) {
            @Override public Context getApplicationContext() { return this; }
            @Override public File getNoBackupFilesDir() { return temp; }
            @Override public String getPackageName() { return "test." + temp.getName(); }
        };

        InetAddress loopback = InetAddress.getByAddress(new byte[]{127, 0, 0, 1});
        try (ServerSocket local = new ServerSocket(0, 1, loopback)) {
            local.setSoTimeout(12000);
            assertEquals("", roundTrip(isolated, local, Login.entered("test", false)));
            String token = roundTrip(isolated, local, Login.entered("test", true));
            assertFalse(token.isEmpty());
            assertEquals(token, roundTrip(isolated, local, Login.saved(token)));
            assertFalse(new File(temp, "registrations.v1").exists());
        } finally {
            KeyStore keys = KeyStore.getInstance("AndroidKeyStore");
            keys.load(null);
            String alias = isolated.getPackageName() + ".saved-access.v1";
            if (keys.containsAlias(alias)) keys.deleteEntry(alias);
            String deviceAlias = isolated.getPackageName() + ".device-trust.v1";
            if (keys.containsAlias(deviceAlias)) keys.deleteEntry(deviceAlias);
            Files.deleteIfExists(temp.toPath().resolve("android-roots.pem"));
            Files.deleteIfExists(temp.toPath());
        }
    }

    private static String roundTrip(Context context, ServerSocket local, Login login) throws Exception {
        AtomicReference<String> unexpected = new AtomicReference<>();
        CountDownLatch stage = new CountDownLatch(1);
        Link.Listener observer = new Link.Listener() {
            @Override public void stage(String message) {
                if (Looper.myLooper() != Looper.getMainLooper()) unexpected.set("worker callback");
                stage.countDown();
            }
            @Override public void connected() { unexpected.set("unexpected connection"); }
            @Override public void frame(int w, int h) { unexpected.set("unexpected frame"); }
            @Override public void stats(int f, int r, String p, String c) { unexpected.set("unexpected stats"); }
            @Override public void ended(String reason) { unexpected.set(reason); }
        };
        try (ImageReader reader = ImageReader.newInstance(64, 64, PixelFormat.RGBA_8888, 2);
             Link link = new Link(context, observer)) {
            link.connectWith("127.0.0.1", local.getLocalPort(), "000000000", login, 2, 144, false);
            assertTrue(stage.await(3, TimeUnit.SECONDS));
            try (Socket incoming = local.accept()) {
                assertTrue(incoming.getInetAddress().isLoopbackAddress());
                incoming.setSoTimeout(5000);
                // A TLS handshake record. Never reply: no login or join occurs.
                assertEquals(22, incoming.getInputStream().read());
                CountDownLatch switched = new CountDownLatch(1);
                link.surface(reader.getSurface(), switched::countDown);
                assertTrue(switched.await(5, TimeUnit.SECONDS));
                link.close();
                link.close();
            }
            CountDownLatch released = new CountDownLatch(1);
            link.surface(null, () -> {
                if (Looper.myLooper() != Looper.getMainLooper()) unexpected.set("worker barrier");
                released.countDown();
            });
            assertTrue("RTC teardown stalled", released.await(15, TimeUnit.SECONDS));
            assertNull(unexpected.get());
            return link.sealedAccess();
        }
    }
}
