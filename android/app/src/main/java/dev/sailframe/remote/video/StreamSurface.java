package dev.sailframe.remote.video;

import android.app.Activity;
import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.os.Process;
import android.view.Choreographer;
import android.view.Display;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.Window;
import android.view.WindowManager;
import java.util.Arrays;

/** Direct MediaCodec -> SurfaceView handoff; native Video owns frame pacing cleanly without GLES copies. */
public final class StreamSurface extends SurfaceView implements AutoCloseable {
    /** Called on the main thread. Complete every switch, including null, after native detachment. */
    public interface Output {
        void surface(Surface input, Runnable afterSwitch);
        void presented();
        void error(String reason);
        default void detachSync() { surface(null, () -> {}); }
        default void displayHz(int hz) {}
        default void onVsync(long frameTimeNanos) {}
        default int directPresentedFps() { return 0; }
    }

    private final Output output;
    private final Object vsyncLock = new Object();
    private boolean surfaceReady;
    private int reportedHz;
    private HandlerThread vsyncThread;
    private Handler vsyncHandler;
    private volatile boolean vsyncActive;
    private int preferredFps = 144, previousModeId, requestedModeId, streamWidth, streamHeight;
    private float previousRefresh, requestedRefresh;
    private boolean closed;
    private DisplayManager displayManager;
    private final Choreographer.FrameCallback vsyncTick = this::onVsyncTick;

    private void onVsyncTick(long frameTimeNanos) {
        if (!vsyncActive) return;
        output.onVsync(frameTimeNanos);
        if (vsyncActive) Choreographer.getInstance().postFrameCallback(vsyncTick);
    }
    private final DisplayManager.DisplayListener displayListener = new DisplayManager.DisplayListener() {
        @Override public void onDisplayAdded(int displayId) {}
        @Override public void onDisplayRemoved(int displayId) {}
        @Override public void onDisplayChanged(int displayId) {
            Display panel = getDisplay();
            if (surfaceReady && panel != null && panel.getDisplayId() == displayId) {
                syncDirectRate();
                if (requestedRefresh > 120.5f && panel.getRefreshRate() < requestedRefresh - 5f) {
                    removeCallbacks(verifyRefresh);
                    post(verifyRefresh);
                }
            }
        }
    };
    private final Runnable verifyRefresh = new Runnable() {
        @Override public void run() {
            if (closed || !surfaceReady) return;
            Display panel = getDisplay();
            if (panel == null) return;
            syncDirectRate();
            if (requestedRefresh <= 120.5f) return;
            float actual = panel.getRefreshRate();
            if (actual >= requestedRefresh - 5f) return;
            Display.Mode active = panel.getMode();
            float ceiling = requestedRefresh - 1f;
            boolean hasBetterFallback = false;
            for (Display.Mode candidate : panel.getSupportedModes()) {
                if (candidate.getPhysicalWidth() == active.getPhysicalWidth()
                        && candidate.getPhysicalHeight() == active.getPhysicalHeight()
                        && candidate.getRefreshRate() <= ceiling
                        && candidate.getRefreshRate() >= actual - 1f) {
                    hasBetterFallback = true;
                    break;
                }
            }
            if (hasBetterFallback) vote(ceiling);
        }
    };

    private final SurfaceHolder.Callback lifecycle = new SurfaceHolder.Callback() {
        @Override public void surfaceCreated(SurfaceHolder holder) {
            if (closed) return;
            surfaceReady = true;
            registerDisplayListener();
            vote();
            syncDirectRate();
            output.surface(holder.getSurface(), () -> {});
        }

        @Override public void surfaceChanged(SurfaceHolder holder, int format, int w, int h) {}

        @Override public void surfaceDestroyed(SurfaceHolder holder) {
            retire();
        }
    };

    public StreamSurface(Context context, Output output) {
        super(context);
        this.output = output;
        getHolder().addCallback(lifecycle);
    }

    /** Limit presentations locally, independently of the encoder's available stream presets. */
    public void rate(int fps) {
        if (closed) return;
        int limit = Math.max(1, Math.min(144, fps));
        if (preferredFps == limit) return;
        preferredFps = limit;
        if (surfaceReady) {
            vote();
            syncDirectRate();
        }
    }

    /** Record stream dimensions while letting MediaCodec own native overlay buffer geometry. */
    public void streamSize(int width, int height) {
        if (closed || width <= 0 || height <= 0) return;
        if (streamWidth == width && streamHeight == height) return;
        streamWidth = width;
        streamHeight = height;
    }

    /** Direct native submissions in the last second. */
    public int presentedFps() {
        return surfaceReady ? output.directPresentedFps() : 0;
    }

    @Override public void close() {
        if (closed) return;
        closed = true;
        getHolder().removeCallback(lifecycle);
        retire();
    }

    private void retire() {
        removeCallbacks(verifyRefresh);
        unregisterDisplayListener();
        stopVsync(true);
        if (reportedHz != 0) {
            reportedHz = 0;
            output.displayHz(0);
        }
        if (surfaceReady) {
            surfaceReady = false;
            output.detachSync();
        }
        if (requestedRefresh != 0 || requestedModeId != 0) setWindowRate(0, 0);
    }

    private void syncDirectRate() {
        int hz = activeHz();
        if (reportedHz != hz) {
            reportedHz = hz;
            output.displayHz(hz);
        }
        if (hz > 0) startVsync();
        else stopVsync(false);
    }

    private void startVsync() {
        synchronized (vsyncLock) {
            if (closed || !surfaceReady || reportedHz <= 0 || vsyncActive) return;
            vsyncActive = true;
            if (vsyncThread == null) {
                vsyncThread = new HandlerThread("Sailframe-Vsync", Process.THREAD_PRIORITY_DISPLAY);
                vsyncThread.start();
                vsyncHandler = new Handler(vsyncThread.getLooper());
            }
            Handler handler = vsyncHandler;
            handler.post(() -> {
                if (!vsyncActive) return;
                Choreographer choreographer = Choreographer.getInstance();
                choreographer.removeFrameCallback(vsyncTick);
                choreographer.postFrameCallback(vsyncTick);
            });
        }
    }

    private void stopVsync(boolean shutdown) {
        synchronized (vsyncLock) {
            vsyncActive = false;
            Handler handler = vsyncHandler;
            HandlerThread thread = vsyncThread;
            if (handler != null) {
                handler.post(() -> Choreographer.getInstance().removeFrameCallback(vsyncTick));
            }
            if (shutdown && thread != null) {
                vsyncHandler = null;
                vsyncThread = null;
                thread.quitSafely();
            }
        }
    }

    private int activeHz() {
        Display panel = getDisplay();
        if (panel == null) return 0;
        Display.Mode mode = panel.getMode();
        return Math.round(mode != null ? mode.getRefreshRate() : panel.getRefreshRate());
    }

    private void registerDisplayListener() {
        if (displayManager != null) return;
        DisplayManager manager = getContext().getSystemService(DisplayManager.class);
        if (manager == null) return;
        manager.registerDisplayListener(displayListener, new Handler(Looper.getMainLooper()));
        displayManager = manager;
    }

    private void unregisterDisplayListener() {
        if (displayManager == null) return;
        displayManager.unregisterDisplayListener(displayListener);
        displayManager = null;
    }

    private void vote() {
        vote(Float.POSITIVE_INFINITY);
    }

    private void vote(float maxRate) {
        removeCallbacks(verifyRefresh);
        Display panel = getDisplay();
        float best = 0;
        int bestModeId = 0;
        if (panel != null) {
            Display.Mode active = panel.getMode();
            Display.Mode[] modes = panel.getSupportedModes();
            float[] rates = new float[modes.length];
            int[] ids = new int[modes.length];
            int n = 0;
            for (Display.Mode candidate : modes) {
                if (active.getPhysicalHeight() != candidate.getPhysicalHeight()
                        || active.getPhysicalWidth() != candidate.getPhysicalWidth()
                        || candidate.getRefreshRate() > maxRate) continue;
                rates[n] = candidate.getRefreshRate();
                ids[n++] = candidate.getModeId();
            }
            best = RefreshMode.choose(preferredFps, Arrays.copyOf(rates, n));
            for (int i = 0; i < n; i++) {
                if (rates[i] == best) {
                    bestModeId = ids[i];
                    break;
                }
            }
        }
        Surface window = getHolder().getSurface();
        int compat = best > 0 ? Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE
                : Surface.FRAME_RATE_COMPATIBILITY_DEFAULT;
        if (Build.VERSION.SDK_INT >= 31 && window.isValid()) {
            window.setFrameRate(best, compat, Surface.CHANGE_FRAME_RATE_ALWAYS);
        } else if (Build.VERSION.SDK_INT >= 30 && window.isValid()) {
            window.setFrameRate(best, compat);
        }
        // Some tablet compositors consider only the activity's hint, not its child layer.
        setWindowRate(best, bestModeId);
        if (surfaceReady) syncDirectRate();
        if (best > 120.5f && Float.isInfinite(maxRate)) postDelayed(verifyRefresh, 600);
    }

    private void setWindowRate(float hz, int modeId) {
        if (!(getContext() instanceof Activity host)) return;
        Window window = host.getWindow();
        WindowManager.LayoutParams params = window.getAttributes();
        if (host.isInPictureInPictureMode() ||
                (requestedModeId == 0 && params.preferredDisplayModeId != 0)) {
            hz = 0;
            modeId = 0;
        }
        if (hz == requestedRefresh && modeId == requestedModeId) return;
        // Only undo our own vote; leave later display choices made by the activity alone.
        if (requestedRefresh == 0 && requestedModeId == 0) {
            previousRefresh = params.preferredRefreshRate;
            previousModeId = params.preferredDisplayModeId;
        }
        boolean restore = hz == 0 && modeId == 0;
        boolean sameRate = params.preferredRefreshRate == requestedRefresh;
        boolean sameMode = params.preferredDisplayModeId == requestedModeId;
        if (!restore || (sameRate && sameMode)) {
            params.preferredRefreshRate = restore ? previousRefresh : hz;
            params.preferredDisplayModeId = restore ? previousModeId : modeId;
            window.setAttributes(params);
        }
        requestedRefresh = hz;
        requestedModeId = modeId;
    }
}
