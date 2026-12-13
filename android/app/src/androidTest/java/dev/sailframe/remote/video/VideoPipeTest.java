package dev.sailframe.remote.video;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.SurfaceTexture;
import android.media.Image;
import android.media.ImageReader;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Surface;

import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.Test;

import java.nio.ByteBuffer;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

import static org.junit.Assert.*;

/** Read back the rendered pixels instead of treating a frame callback as proof of display. */
public final class VideoPipeTest {
    private static final int WIDTH = 96, HEIGHT = 64;

    private static void main(Runnable task) {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(task);
    }

    private static final class Session implements StreamSurface.Output, AutoCloseable {
        final CountDownLatch ready = new CountDownLatch(1);
        final CountDownLatch displayed = new CountDownLatch(1);
        final CountDownLatch detached = new CountDownLatch(1);
        final AtomicReference<String> failure = new AtomicReference<>();
        final AtomicInteger notices = new AtomicInteger();
        VideoPipe pipe;
        Surface producer;
        Runnable finishDetach;

        void open(ImageReader reader) throws Exception {
            main(() -> {
                pipe = new VideoPipe(reader.getSurface(), this);
                pipe.start();
            });
            assertTrue("Missing decoder surface", ready.await(5, TimeUnit.SECONDS));
            assertNull(failure.get());
            assertTrue(producer.isValid());
        }

        private void checkThread() {
            if (Looper.myLooper() != Looper.getMainLooper())
                failure.compareAndSet(null, "Output callback off main thread");
        }

        @Override public void surface(Surface surface, Runnable afterSwitch) {
            checkThread();
            if (surface == null) {
                if (finishDetach != null) failure.compareAndSet(null, "Duplicate detach");
                finishDetach = afterSwitch;
                detached.countDown();
            } else {
                producer = surface;
                afterSwitch.run();
                ready.countDown();
            }
        }

        @Override public void presented() {
            checkThread();
            notices.incrementAndGet();
            displayed.countDown();
        }

        @Override public void error(String reason) {
            failure.compareAndSet(null, reason);
            ready.countDown();
            displayed.countDown();
        }

        void stop() throws Exception {
            main(pipe::close);
            assertTrue("Missing null surface", detached.await(5, TimeUnit.SECONDS));
        }

        @Override public void close() throws Exception {
            if (pipe == null) return;
            if (producer == null) main(pipe::close);
            else stop();
            if (finishDetach != null) finishDetach.run();
            assertNull(failure.get());
        }
    }

    // Three unequal regions make both a vertical flip and a horizontal flip observable.
    private static void paint(Surface producer, boolean black) {
        Canvas canvas = producer.lockCanvas(null);
        try {
            canvas.drawColor(black ? Color.BLACK : Color.CYAN);
            if (!black) {
                Paint ink = new Paint();
                float w = canvas.getWidth(), h = canvas.getHeight();
                ink.setColor(Color.RED);
                canvas.drawRect(w / 3, 0, w, h / 2, ink);
                ink.setColor(Color.GREEN);
                canvas.drawRect(w / 3, h / 2, w, h, ink);
            }
        } finally {
            producer.unlockCanvasAndPost(canvas);
        }
    }

    private static Image poll(ImageReader reader, long timeoutMs) {
        long until = SystemClock.elapsedRealtime() + timeoutMs;
        do {
            Image image = reader.acquireNextImage();
            if (image != null) return image;
            SystemClock.sleep(8);
        } while (SystemClock.elapsedRealtime() < until);
        return null;
    }

    private static void idle(ImageReader reader) {
        try (Image extra = poll(reader, 200)) {
            assertNull("Output submitted without a new source frame", extra);
        }
    }

    private static void pixel(Image frame, int x, int y, int color) {
        Image.Plane plane = frame.getPlanes()[0];
        ByteBuffer data = plane.getBuffer();
        int offset = data.position() + plane.getRowStride() * y + plane.getPixelStride() * x;
        int[] rgba = {Color.red(color), Color.green(color), Color.blue(color), Color.alpha(color)};
        for (int c = 0; c < rgba.length; ++c) {
            assertEquals("Pixel " + x + "," + y + " channel " + c,
                    rgba[c], data.get(offset + c) & 255, 4);
        }
    }

    private static void verify(ImageReader reader, boolean black) {
        try (Image image = poll(reader, 4000)) {
            assertNotNull("No output image", image);
            assertEquals(WIDTH, image.getWidth());
            assertEquals(HEIGHT, image.getHeight());
            pixel(image, 12, 16, black ? Color.BLACK : Color.CYAN);
            pixel(image, 72, 16, black ? Color.BLACK : Color.RED);
            pixel(image, 72, 48, black ? Color.BLACK : Color.GREEN);
        }
    }

    @Test public void firstFrameIsRealAndBlackIsNotFiltered() throws Exception {
        try (ImageReader reader = ImageReader.newInstance(WIDTH, HEIGHT, PixelFormat.RGBA_8888, 4);
             Session session = new Session()) {
            session.open(reader);
            idle(reader);
            assertEquals(0, session.notices.get());
            assertEquals(0, session.pipe.presentedFps());
            paint(session.producer, false);
            verify(reader, false);
            assertTrue(session.displayed.await(3, TimeUnit.SECONDS));
            assertEquals(1, session.pipe.presentedFps());
            paint(session.producer, true);
            verify(reader, true);
            idle(reader);
            assertEquals(1, session.notices.get());
            long deadline = SystemClock.elapsedRealtime() + 2500;
            while (session.pipe.presentedFps() > 0 && SystemClock.elapsedRealtime() < deadline)
                SystemClock.sleep(25);
            assertEquals("An idle stream must age out", 0, session.pipe.presentedFps());
        }
    }

    @Test public void lateDecoderFramesDrainWithoutRepaintingOrBlockingRecreation() throws Exception {
        try (ImageReader reader = ImageReader.newInstance(WIDTH, HEIGHT, PixelFormat.RGBA_8888, 4)) {
            try (Session old = new Session()) {
                old.open(reader);
                paint(old.producer, false);
                verify(reader, false);
                old.stop();
                // Defer the native detach acknowledgement until after more than one
                // buffer queue's worth of frames, as can happen during rotation.
                FutureTask<Void> drain = new FutureTask<>(() -> {
                    for (int i = 0; i < 8; ++i) paint(old.producer, true);
                    return null;
                });
                Thread producer = new Thread(drain, "Late frames");
                producer.setDaemon(true);
                producer.start();
                drain.get(5, TimeUnit.SECONDS);
                idle(reader);
            }
            try (Session replacement = new Session()) {
                replacement.open(reader);
                idle(reader);
                paint(replacement.producer, false);
                verify(reader, false);
            }
        }
    }

    @Test public void failedPresentationStillDrainsUntilDecoderAcknowledgesDetach() throws Exception {
        try (ImageReader reader = ImageReader.newInstance(WIDTH, HEIGHT, PixelFormat.RGBA_8888, 4);
             Session session = new Session()) {
            session.open(reader);
            AtomicInteger reads = new AtomicInteger();
            // Inject one failed latch without touching GL on the instrumentation thread.
            SurfaceTexture source = new SurfaceTexture(false) {
                @Override public void updateTexImage() {
                    if (reads.incrementAndGet() == 1) throw new IllegalStateException("test latch failure");
                }
            };
            try {
                session.pipe.onFrameAvailable(source);
                assertTrue(session.detached.await(5, TimeUnit.SECONDS));
                assertTrue(session.displayed.await(5, TimeUnit.SECONDS));
                assertEquals("无法读取解码画面", session.failure.getAndSet(null));
                // The native side has not acknowledged the null surface yet.
                session.pipe.onFrameAvailable(source);
                assertEquals("A late frame must still be consumed", 2, reads.get());
                idle(reader);
                assertEquals(0, session.pipe.presentedFps());
                assertEquals(0, session.notices.get());
            } finally {
                source.release();
            }
        }
    }
}
