package dev.sailframe.remote.video;

import android.graphics.SurfaceTexture;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;
import android.view.Choreographer;
import android.view.Surface;

import java.util.concurrent.CountDownLatch;

/** One window generation. All texture work and display callbacks share a single render looper. */
final class VideoPipe implements AutoCloseable, Choreographer.FrameCallback,
        SurfaceTexture.OnFrameAvailableListener {
    private final Surface target;
    private final StreamSurface.Output output;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final HandlerThread thread = new HandlerThread("Sailframe display", Process.THREAD_PRIORITY_DISPLAY);
    private final TextureStage stage = new TextureStage();
    private final long[] postedAt = new long[256];
    private int writeIndex;

    private Handler render;
    private boolean attached;
    private volatile boolean stopping;
    private volatile int fps = 144, panelHz;

    // Render thread only:
    private Choreographer clock;
    private final FramePacer pacer = new FramePacer();
    private boolean latched, firstSwap, failed;

    VideoPipe(Surface target, StreamSurface.Output output) {
        this.target = target;
        this.output = output;
    }

    void rate(int fps) {
        this.fps = fps;
    }

    void panelHz(int hz) {
        this.panelHz = Math.max(0, hz);
    }

    void start() {
        if (render != null || stopping) return;
        thread.start();
        render = new Handler(thread.getLooper());
        render.post(() -> {
            if (stopping) return;
            try {
                clock = Choreographer.getInstance();
                Surface decoder = stage.open(target, this, render);
                ui.post(() -> {
                    if (stopping) return;
                    attached = true;
                    output.surface(decoder, () -> {});
                });
            } catch (RuntimeException e) {
                fail("无法初始化视频显示", e);
            }
        });
    }

    void resize(int width, int height) {
        if (stopping || width <= 0 || height <= 0) return;
        render.post(() -> {
            if (!stopping && stage.resize(width, height) && latched) requestFrame();
        });
    }

    @Override public void onFrameAvailable(SurfaceTexture input) {
        // Keep draining until native detach, including after an output/read failure.
        // requestFrame() blocks draws in both cases; fail() reports only once.
        // Several arrivals before the next vsync cost one draw and no per-frame copy.
        try {
            input.updateTexImage();
            latched = true;
            requestFrame();
        } catch (RuntimeException e) {
            fail("无法读取解码画面", e);
        }
    }

    private void requestFrame() {
        if (!stopping && !failed && pacer.offer()) clock.postFrameCallback(this);
    }

    @Override public void doFrame(long frameTimeNanos) {
        if (stopping || failed) return;
        int limit = fps;
        int refresh = panelHz;
        boolean ready = refresh > 0 && limit >= refresh
                ? pacer.takeImmediate()
                : pacer.take(frameTimeNanos, limit);
        if (!ready) {
            if (pacer.pending()) clock.postFrameCallback(this);
            return;
        }
        try {
            stage.swap();
            synchronized (postedAt) {
                postedAt[writeIndex] = SystemClock.elapsedRealtimeNanos();
                writeIndex = (writeIndex + 1) % postedAt.length;
            }
            if (!firstSwap) {
                firstSwap = true;
                ui.post(() -> { if (!stopping) output.presented(); });
            }
        } catch (RuntimeException e) {
            fail("画面输出中断，请重新连接", e);
        }
    }

    int presentedFps() {
        synchronized (postedAt) {
            long cutoff = SystemClock.elapsedRealtimeNanos() - 1_000_000_000L;
            int count = 0;
            for (long stamp : postedAt) if (stamp != 0 && stamp > cutoff) count++;
            return count;
        }
    }

    private void fail(String reason, RuntimeException e) {
        if (stopping || failed) return;
        failed = true;
        Log.w("SailframeDisplay", reason, e);
        ui.post(() -> {
            if (!stopping) {
                close();
                output.error(reason);
            }
        });
    }

    @Override public void close() {
        if (stopping) return;
        stopping = true;
        if (render == null) return;

        // SurfaceHolder requires that all draws finish before surfaceDestroyed returns.
        // The render thread never waits on the main thread or the RTC executor.
        CountDownLatch parked = new CountDownLatch(1);
        render.postAtFrontOfQueue(() -> {
            try {
                if (pacer.pending()) clock.removeFrameCallback(this);
                stage.detachWindow();
            } finally {
                parked.countDown();
            }
        });
        boolean interrupted = false;
        while (parked.getCount() != 0) {
            try {
                parked.await();
            } catch (InterruptedException e) {
                interrupted = true;
            }
        }
        if (interrupted) Thread.currentThread().interrupt();

        // Do not abandon the producer's queue until the old decoder has left this surface.
        Runnable finish = () -> render.postAtFrontOfQueue(() -> {
            try {
                stage.close();
            } finally {
                thread.quit();
            }
        });
        if (attached) output.surface(null, finish);
        else finish.run();
    }
}
