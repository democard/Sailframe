package dev.sailframe.remote.engine;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.Surface;
import dev.sailframe.remote.FrameLimit;
import dev.sailframe.remote.RouteMode;
import dev.sailframe.remote.ServerProfile;
import dev.sailframe.remote.VideoPreference;
import dev.sailframe.remote.input.TouchFrame;

import org.json.JSONException;
import org.json.JSONObject;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Base64;
import java.util.BitSet;
import java.util.Objects;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * One outgoing, foreground-only control session. The caller owns each Surface
 * until its replacement/detachment callback. All callbacks run on main.
 */
public final class Link implements AutoCloseable {
    public interface Listener {
        void stage(String message);
        void connected();
        default void approvalPending() { stage("请在电脑上允许本次连接"); }
        void frame(int width, int height);
        default void presented() {}
        void stats(int decodedFps, int rttMs, String path, String codec);
        default void presentationTotals(long pendingReplaced, long submitFailed) {}
        default void transportStats(long inboundVideoBps, long inboundVideoPackets,
                                    float inboundVideoLoss) {}
        void ended(String reason);
        default void savedAccessRejected() {}
        default void cursor(CursorState state) {}
        default void cursorImage(CursorImage image) {}
        default void desktopWidth(int pixels) {}
        default void nativeTouchSupported(boolean supported) {}
        default void captureFpsSupported(boolean supported) {}
        default void videoApplied(int quality, int fps, boolean accepted) {}
        default void platform(String hostPlatform) {}
        default void textSupported(boolean supported) {}
        default void privacyScreenSupported(boolean supported) {}
        default void privacyScreenChanged(boolean enabled, boolean accepted) {}
        default void audioSupported(boolean supported) {}
        default void audioStateChanged(boolean audioEnabled, boolean hostMuted, boolean accepted) {}
        default void fileTransferSupported(boolean supported) {}
        default void fileTransfersChanged(java.util.List<FileTransfer.TransferItem> items) {}
        default void fileReceived(String name, android.net.Uri uri) {}
        default void powerControlSupported(boolean supported) {}
        default void wolMacs(java.util.List<String> macs) {}
        default void powerStateChanged(String action, boolean accepted) {}
    }

    // Peer construction, key storage, input and teardown have one owner, even
    // across a rapid reconnect. Media never waits on this thread for playback.
    private static final ScheduledThreadPoolExecutor RTC =
            new ScheduledThreadPoolExecutor(1, task -> new Thread(task, "Sailframe-RTC"));
    static { RTC.setRemoveOnCancelPolicy(true); }

    // Native event and stream IDs; see engine/bridge.cpp.
    private static final int REGISTRATION = 1, SIGNAL = 2, CONNECTION = 3,
            NETWORK = 4, CONTROL = 5, CURSOR = 6, FRAME = 7, DELIVERY = 8,
            FILE_DATA = 9, FILE_FEEDBACK = 10;
    private static final int SYSTEM = 0, KEYBOARD = 1, MOUSE = 2, MOUSE_MOVE = 3,
            FILE = 4, FILE_FEEDBACK_STREAM = 5;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final Context context;
    private final Listener listener;
    private final AtomicBoolean started = new AtomicBoolean(), closed = new AtomicBoolean();

    private static final long AUTO_DIRECT_TIMEOUT_MS = 4500;

    private volatile String sealedAccess = "";
    private volatile int lastPresentedFps;
    private volatile int activeEpoch, generation;

    private final Object vsyncLock = new Object();
    private long vsyncHandle;
    private final Object fileSendLock = new Object();
    private long fileSendHandle;
    private final FileTransfer files;
    private final DirectNetwork directNetwork;

    // RTC thread only.
    private long handle;
    private int displayHz;
    private LocalIdentity vault;
    private String signalHost, cachedIdentity, cachedRoots;
    private int signalPort;
    private boolean autoRelayFallback;
    private boolean bypassProxy = true, bypassFallbackTried;
    private String localId, target, devicePublicKey;
    private byte[] secret;
    private boolean usingSavedAccess;
    private ControllerAttempt attempt;
    private boolean registered, unresponsive, transportUp, encrypted, connected;
    private Surface output;
    private NetworkStats latestNetwork = NetworkStats.parse(null);
    private boolean presented, windows, canText, canChangeVideo, highRate, exactCapture,
            canPrivacyScreen, canAudio, canFileTransfer, canPowerControl;
    private JSONObject earlyInfo;
    private CursorState lastCursor;
    private int quality, fps, preference = VideoPreference.DEFAULT, rtt = -1;
    private int routeMode = RouteMode.AUTO;
    private final VideoRequests videoRequests = new VideoRequests();
    private boolean orderedVideo;
    private long videoRevision, sampleStart;
    private String path = "", codec = "";
    private ScheduledFuture<?> deadline, approvalDeadline, directFallbackDeadline, refresh, ticker;
    private ScheduledFuture<?> videoRetry, videoDeadline;
    private final BitSet keys = new BitSet(256), buttons = new BitSet(3);
    private float x, y;
    private boolean canTouch, touching;
    private final Object moveLock = new Object();
    private final MoveGate pointerMoves = new MoveGate(), touchMoves = new MoveGate();
    private float pendingPointerX, pendingPointerY;
    private TouchFrame pendingTouchMove;

    public Link(Context context, Listener listener) {
        this.context = context.getApplicationContext();
        this.listener = Objects.requireNonNull(listener);
        this.directNetwork = new DirectNetwork(this.context);
        this.files = new FileTransfer(this.context, (feedback, bytes) -> {
            synchronized (fileSendLock) {
                if (fileSendHandle == 0 || closed.get()) return -2;
                return nSendResult(fileSendHandle, feedback ? FILE_FEEDBACK_STREAM : FILE, bytes);
            }
        }, new FileTransfer.Callbacks() {
            @Override public void onChanged(java.util.List<FileTransfer.TransferItem> items) {
                ui(() -> listener.fileTransfersChanged(items));
            }
            @Override public void onReceived(String name, android.net.Uri uri) {
                ui(() -> listener.fileReceived(name, uri));
            }
        });
    }

    public void connectWith(String host, int port, String deviceId, Login login,
                            int quality, int fps, boolean forceRelay) {
        connectWith(host, port, deviceId, login, quality, fps, VideoPreference.DEFAULT, forceRelay);
    }

    public void connectWith(ServerProfile profile, String deviceId, Login login,
                            int quality, int fps, int preference, int routeMode,
                            boolean bypassProxy) {
        if (profile == null) throw new IllegalArgumentException("Missing server profile");
        connectWith(profile.host, profile.port, profile, deviceId, login, quality, fps,
                preference, routeMode, bypassProxy);
    }

    public void connectWith(String host, int port, String deviceId, Login login,
                            int quality, int fps, int preference, boolean forceRelay) {
        connectWith(host, port, null, deviceId, login, quality, fps, preference,
                forceRelay ? RouteMode.RELAY : RouteMode.AUTO, true);
    }

    private void connectWith(String host, int port, ServerProfile profile, String deviceId,
                             Login login, int quality, int fps, int preference, int routeMode,
                             boolean bypassProxy) {
        if (!started.compareAndSet(false, true)) return;
        execute(() -> {
            if (host == null || host.isEmpty() || host.length() > 255 ||
                    host.indexOf('\0') >= 0 || host.contains("@") ||
                    (host.contains("://") && !host.startsWith("wss://") && !host.startsWith("https://")) ||
                    port < 1 || port > 65535) {
                fail("请检查服务器地址和端口");
                return;
            }
            if (deviceId == null || !deviceId.matches("[0-9]{9}") || !login.valid()) {
                fail("请输入 9 位设备 ID 和远端密码");
                return;
            }
            if (!validVideo(quality, fps, preference)) {
                fail("不支持这组画质和帧率");
                return;
            }
            this.quality = quality;
            this.fps = fps;
            this.preference = preference;
            this.routeMode = RouteMode.normalize(routeMode);
            this.bypassProxy = bypassProxy;
            this.bypassFallbackTried = false;
            target = deviceId;
            stage("正在连接信令服务器");
            try {
                System.loadLibrary("sailframe");
                vault = new LocalIdentity(context, host, port);
                String identity = vault.load();
                devicePublicKey = vault.devicePublicKey();
                String roots = profile == null ? SignalTrust.export(context, host, port)
                        : SignalTrust.export(context, profile);
                if (closed.get()) return;
                if (!prepareLogin(login, host, port)) return;
                signalHost = host;
                signalPort = port;
                cachedIdentity = identity;
                cachedRoots = roots;
                autoRelayFallback = false;
                openEngine(this.routeMode == RouteMode.AUTO ? RouteMode.DIRECT : this.routeMode);
            } catch (SignalTrust.MissingAnchor error) {
                fail((profile == null ? "平板未安装匹配的服务器根证书"
                        : "平板未安装与“" + profile.name + "”服务器指纹匹配的根证书") + "，请核对后再连接");
            } catch (LinkageError error) {
                fail("无法加载连接引擎，请使用支持 ARM64 的设备");
            } catch (Exception error) {
                fail("无法读取本机安全存储或系统证书");
            }
        });
    }

    private void openEngine(int nativeRouteMode) {
        if (closed.get() || signalHost == null || cachedIdentity == null || cachedRoots == null) return;
        final boolean useBypass = bypassProxy && !bypassFallbackTried;
        if (useBypass) directNetwork.bindIfVpnActive();
        else directNetwork.release();
        activeEpoch++;
        attempt = new ControllerAttempt();
        handle = nOpen(signalHost, signalPort, cachedIdentity, cachedRoots, target, quality,
                FrameLimit.request(fps), nativeRouteMode, useBypass);
        if (handle == 0) {
            fail("连接引擎初始化失败，请检查服务器地址");
            return;
        }
        synchronized (vsyncLock) { vsyncHandle = handle; }
        synchronized (fileSendLock) { fileSendHandle = handle; }
        if (displayHz > 0) nDisplayHz(handle, displayHz);
        if (output != null) attach();
        cancel(deadline);
        deadline = later(autoRelayFallback ? 25000 : 40000,
                () -> fail("连接超时，请确认电脑在线并检查服务器设置"));
    }

    private boolean prepareLogin(Login login, String host, int port) {
        usingSavedAccess = !login.sealed.isEmpty();
        SavedAccess vault = new SavedAccess(context, host, port, target);
        try {
            if (usingSavedAccess) {
                secret = vault.open(login.sealed);
                sealedAccess = login.sealed;
            } else {
                secret = login.password.getBytes(StandardCharsets.UTF_8);
                if (login.remember) sealedAccess = vault.seal(secret);
            }
            return true;
        } catch (Exception e) {
            if (!usingSavedAccess) {
                fail("无法加密保存密码，请取消勾选后重试");
            } else if (SavedAccess.invalidated(e)) {
                uiRejectedAccess();
                fail("保存的密码已失效，请重新输入");
            } else {
                fail("暂时无法读取已保存的密码，请稍后重试");
            }
            return false;
        }
    }

    // Posted before ended(), including when the failure closes the link immediately.
    private void uiRejectedAccess() {
        main.post(listener::savedAccessRejected);
    }

    /** Persist only when the UI confirms the first authenticated Windows frame. */
    public String sealedAccess() {
        return sealedAccess;
    }

    public void setDisplayHz(int hz) {
        execute(() -> {
            if (displayHz == hz) return;
            displayHz = hz;
            if (handle != 0) nDisplayHz(handle, hz);
        });
    }

    public void vsync(long frameTimeNanos) {
        synchronized (vsyncLock) {
            if (vsyncHandle != 0) nVsync(vsyncHandle, frameTimeNanos);
        }
    }

    /** Synchronous teardown barrier so direct SurfaceView destruction never races MediaCodec. */
    public void detachSurfaceSync() {
        CountDownLatch done = new CountDownLatch(1);
        RTC.execute(() -> {
            try {
                output = null;
                if (handle != 0) attach();
            } finally {
                done.countDown();
            }
        });
        boolean interrupted = false;
        try {
            if (!done.await(1500, TimeUnit.MILLISECONDS)) {
                Log.w("SailframeDisplay", "Timed out waiting for direct surface detach");
            }
        } catch (InterruptedException e) {
            interrupted = true;
        }
        if (interrupted) Thread.currentThread().interrupt();
    }

    public int presentedFps() {
        return lastPresentedFps;
    }

    public void surface(Surface surface, Runnable afterSwitch) {
        // This barrier must run even when an explicit close races surface loss.
        RTC.execute(() -> {
            try {
                if (!closed.get()) {
                    output = surface;
                    if (handle != 0) attach();
                } else if (handle != 0) {
                    nWindow(handle, null, ++generation);
                }
            } finally {
                if (afterSwitch != null) main.post(afterSwitch);
            }
        });
    }

    private void attach() {
        cancel(refresh);
        releaseInput();
        presented = false;
        if (output != null && !output.isValid()) output = null;
        if (!nWindow(handle, output, ++generation)) {
            fail("无法连接显示画面");
            return;
        }
        if (connected) {
            startSampling();
            if (output != null) waitForPicture(0);
        }
    }

    private void waitForPicture(int attempt) {
        if (presented || output == null || approvalDeadline != null) return;
        if (attempt >= 10) {
            fail("未收到首帧，请检查电脑端屏幕采集后重试");
            return;
        }
        nRefresh(handle);
        refresh = later(1400, () -> waitForPicture(attempt + 1));
    }

    public void key(int vk, boolean down) {
        if (vk < 1 || vk > 255) return;
        execute(() -> {
            if (!canInput()) return;
            if (send(KEYBOARD, Payloads.key(vk, down))) keys.set(vk, down);
        });
    }

    // Guarded by moveLock along with the payload. A canceled callback may
    // already be running: it must not clear the next gesture's timer.
    static final class MoveGate {
        private long serial, scheduled, lastMs;
        private ScheduledFuture<?> timer;

        long reserve() {
            if (scheduled != 0) return 0;
            scheduled = ++serial;
            return scheduled;
        }

        boolean current(long ticket) {
            return ticket != 0 && scheduled == ticket;
        }

        long delay(long now, int displayHz, boolean dragging) {
            if (lastMs == 0) return 0;
            // Keep the 8 ms budget on ordinary panels. At 144 Hz samples
            // arrive 6 or 7 whole milliseconds apart on this clock.
            int interval = dragging ? 4 : 8;
            if (!dragging && displayHz > 125) interval = 1000 / Math.min(144, displayHz);
            return Math.max(0, interval - (now - lastMs));
        }

        void dispatched(long now) {
            scheduled = 0;
            timer = null;
            lastMs = now;
        }

        void reset() {
            cancel(timer);
            dispatched(0);
        }
    }

    public void pointer(float x, float y, int flag, int wheel) {
        if (!Float.isFinite(x) || !Float.isFinite(y) || flag < 0 || flag > 8) return;
        if (flag == 0 && wheel == 0) {
            long ticket;
            synchronized (moveLock) {
                pendingPointerX = x;
                pendingPointerY = y;
                ticket = pointerMoves.reserve();
            }
            if (ticket != 0) execute(() -> flushPointerMove(ticket));
            return;
        }
        synchronized (moveLock) {
            pointerMoves.reset();
        }
        execute(() -> {
            if (!canInput()) return;
            this.x = clamp(x);
            this.y = clamp(y);
            if (send(MOUSE, Payloads.pointer(this.x, this.y, flag, wheel)) && flag >= 1 && flag <= 6) {
                buttons.set((flag - 1) / 2, (flag & 1) != 0);
            }
        });
    }

    private void flushPointerMove(long ticket) {
        float px, py;
        synchronized (moveLock) {
            if (!pointerMoves.current(ticket)) return;
            long now = SystemClock.elapsedRealtime();
            long delay = pointerMoves.delay(now, displayHz, !buttons.isEmpty());
            if (delay > 0) {
                pointerMoves.timer = later(delay, () -> flushPointerMove(ticket));
                return;
            }
            pointerMoves.dispatched(now);
            px = pendingPointerX;
            py = pendingPointerY;
        }
        if (!canInput()) return;
        this.x = clamp(px);
        this.y = clamp(py);
        nSend(handle, buttons.isEmpty() ? MOUSE_MOVE : MOUSE, Payloads.pointer(this.x, this.y, 0, 0));
    }

    public void touch(TouchFrame frame) {
        if (frame.coalescable) {
            long ticket;
            synchronized (moveLock) {
                pendingTouchMove = frame;
                ticket = touchMoves.reserve();
            }
            if (ticket != 0) execute(() -> flushTouchMove(ticket));
            return;
        }
        synchronized (moveLock) {
            touchMoves.reset();
            pendingTouchMove = null;
        }
        execute(() -> {
            if (canInput() && canTouch && send(MOUSE, frame.bytes)) touching = frame.contactsRemain;
        });
    }

    private void flushTouchMove(long ticket) {
        TouchFrame frame;
        synchronized (moveLock) {
            if (!touchMoves.current(ticket)) return;
            long now = SystemClock.elapsedRealtime();
            long delay = touchMoves.delay(now, displayHz, false);
            if (delay > 0) {
                touchMoves.timer = later(delay, () -> flushTouchMove(ticket));
                return;
            }
            touchMoves.dispatched(now);
            frame = pendingTouchMove;
            pendingTouchMove = null;
        }
        if (!canInput() || !canTouch) return;
        if (send(MOUSE, frame.bytes)) touching = frame.contactsRemain;
    }

    public void text(String text) {
        if (text == null || text.isEmpty() || text.length() > 16384 ||
                text.indexOf('\0') >= 0 || text.getBytes(StandardCharsets.UTF_8).length > 16384) return;
        execute(() -> {
            if (canInput() && canText) send(KEYBOARD, Payloads.text(text));
        });
    }

    public void privacyScreen(boolean enabled) {
        execute(() -> {
            if (connected && canPrivacyScreen && handle != 0) {
                send(SYSTEM, Payloads.privacyScreen(enabled));
            }
        });
    }

    public void refreshPicture() {
        execute(() -> {
            if (connected && handle != 0 && output != null) nRefresh(handle);
        });
    }

    public void audioControl(boolean audioEnabled, boolean hostMuted) {
        execute(() -> {
            if (handle != 0) nAudioEnabled(handle, audioEnabled);
            if (connected && canAudio && handle != 0) {
                send(SYSTEM, Payloads.audioControl(audioEnabled, hostMuted));
            }
        });
    }

    public void powerControl(String action) {
        execute(() -> {
            if (connected && canPowerControl && handle != 0) {
                send(SYSTEM, Payloads.powerControl(action));
            }
        });
    }

    public void sendFile(android.net.Uri uri) {
        if (uri != null && !closed.get()) files.enqueueSend(uri);
    }

    public void cancelFileTransfer(int id) {
        files.cancel(id);
    }

    public java.util.List<FileTransfer.TransferItem> fileTransfers() {
        return files.snapshot();
    }

    private boolean canInput() {
        return connected && windows && presented;
    }

    private void releaseTouch() {
        if (touching) nSend(handle, MOUSE, TouchFrame.CANCEL.bytes);
        touching = false;
    }

    private void clearMoves() {
        synchronized (moveLock) {
            pointerMoves.reset();
            touchMoves.reset();
            pendingTouchMove = null;
        }
    }

    private void releaseInput() {
        clearMoves();
        releaseTouch();
        for (int vk = keys.nextSetBit(0); vk >= 0; vk = keys.nextSetBit(vk + 1)) {
            nSend(handle, KEYBOARD, Payloads.key(vk, false));
        }
        for (int button = buttons.nextSetBit(0); button >= 0; button = buttons.nextSetBit(button + 1)) {
            nSend(handle, MOUSE, Payloads.pointer(x, y, button * 2 + 2, 0));
        }
        keys.clear();
        buttons.clear();
    }

    public void video(int quality, int fps) {
        long revision = videoRequests.select();
        execute(() -> setVideo(quality, fps, preference, revision));
    }

    public void video(int quality, int fps, int preference) {
        long revision = videoRequests.select();
        execute(() -> setVideo(quality, fps, preference, revision));
    }

    private void setVideo(int quality, int fps, int preference, long revision) {
        if (revision < videoRevision) return;
        videoRevision = revision;
        if (!validVideo(quality, fps, preference)) {
            ui(() -> {
                if (videoRequests.selected(revision)) listener.videoApplied(quality, fps, false);
            });
            return;
        }
        this.quality = quality;
        this.fps = fps;
        this.preference = preference;
        if (connected && windows) applyVideo();
    }

    private void applyVideo() {
        var request = videoRequests.begin(videoRevision, quality, fps, preference, exactCapture,
                orderedVideo, SystemClock.elapsedRealtime());
        if (request == null) return;
        cancel(videoRetry);
        cancel(videoDeadline);
        if (!canChangeVideo || (!highRate && request.rate > 60)) {
            finishVideo(request, false);
            return;
        }
        byte[] payload = Payloads.video(request.quality, request.rate, request.preference,
                request.id, request.capture, request.ordered);
        videoDeadline = later(VideoRequests.TIMEOUT_MS, () -> finishVideo(request, false));
        if (request.ordered) {
            videoRetry = later(VideoRequests.RETRY_MS, () -> {
                if (videoRequests.takeRetry(request, SystemClock.elapsedRealtime()))
                    nSend(handle, SYSTEM, payload);
            });
        }
        if (!nSend(handle, SYSTEM, payload) && !request.ordered) finishVideo(request, false);
    }

    private void finishVideo(VideoRequests.Request request, boolean accepted) {
        if (!videoRequests.finish(request)) return;
        cancel(videoRetry);
        cancel(videoDeadline);
        ui(() -> {
            if (videoRequests.current(request))
                listener.videoApplied(request.quality, request.reportedFps(), accepted);
        });
    }

    private static boolean validVideo(int quality, int fps, int preference) {
        return quality >= 0 && quality <= 2 && fps >= 1 && fps <= 144
                && VideoPreference.isValid(preference);
    }

    private boolean send(int stream, byte[] message) {
        if (nSend(handle, stream, message)) return true;
        fail("控制通道已中断，请重新连接");
        return false;
    }

    // JNI calls on MiniRTC and presentation threads. Never re-enter a peer on
    // its callback stack, especially when handling a close or rejected join.
    @SuppressWarnings("unused")
    private void onNative(int kind, int a, int b, int c, byte[] data) {
        final int epoch = activeEpoch;
        execute(() -> {
            if (epoch != activeEpoch || handle == 0) return;
            switch (kind) {
                case REGISTRATION -> register(data);
                case SIGNAL -> signal(a, b != 0);
                case CONNECTION -> connection(a);
                case NETWORK -> network(a, b, c != 0,
                        data == null ? "" : new String(data, StandardCharsets.UTF_8));
                case FRAME -> {
                    if (connected && c == generation && output != null) {
                        presented = true;
                        cancel(refresh);
                        ui(() -> {
                            if (epoch != activeEpoch || c != generation) return;
                            listener.frame(a, b);
                            listener.presented();
                        });
                    }
                }
                case FILE_DATA -> {
                    if (connected && data != null) files.onData(data);
                }
                case FILE_FEEDBACK -> {
                    if (connected && data != null) files.onFeedback(data);
                }
                case CONTROL, CURSOR, DELIVERY -> {
                    if (data == null) return;
                    try {
                        JSONObject event = new JSONObject(new String(data, StandardCharsets.UTF_8));
                        if (kind == CONTROL) control(event);
                        else if (kind == CURSOR) cursor(event, a != 0);
                        else if (kind == DELIVERY && !connected && target.equals(event.optString("transmission_id"))) {
                            unresponsive = "REMOTE_UNRESPONSIVE".equals(event.optString("error_code"));
                            if ("checking".equals(event.optString("status"))) stage("正在确认电脑在线状态");
                        }
                    } catch (JSONException malformed) {
                        // Optional, unrecognized peer messages have no effect.
                    }
                }
            }
        });
    }

    private void register(byte[] data) {
        if (data == null) {
            fail("服务器返回的本机身份无效");
            return;
        }
        String identity = new String(data, StandardCharsets.UTF_8);
        Arrays.fill(data, (byte) 0);
        int at = identity.indexOf('@');
        localId = at < 0 ? identity : identity.substring(0, at);
        if (!localId.matches("[0-9]{9}")) {
            fail("服务器返回的本机身份无效");
            return;
        }
        if (at >= 0) {
            try {
                vault.save(identity);
                cachedIdentity = identity;
            } catch (Exception error) {
                fail("无法安全保存本机身份");
                return;
            }
        }
        startController();
    }

    private void signal(int status, boolean controller) {
        if (connected || transportUp) return;
        if (!controller) registered = status == 1;
        switch (status) {
            case 1 -> {
                if (controller) join();
                else startController();
            }
            case 2 -> {
                if (!registered && directNetwork.isBound() && !bypassFallbackTried) {
                    fallbackFromBypass();
                    return;
                }
                fail("信令登录失败，请检查服务器和网络");
            }
            case 3, 4, 5 -> stage("正在恢复信令连接");
            case 6 -> fail("服务器 TLS 证书校验失败");
            case 7 -> stage("服务器正在重启");
        }
    }

    // RTC thread only. Login notifications can repeat on a signaling reconnect.
    // Only a new engine (including AUTO's relay fallback) gets a fresh attempt.
    static final class ControllerAttempt {
        private boolean started, joinRequested;

        boolean start() {
            if (started) return false;
            started = true;
            return true;
        }

        boolean requestJoin() {
            if (!started || joinRequested) return false;
            joinRequested = true;
            return true;
        }
    }

    private void startController() {
        if (!registered || localId == null || closed.get() || !attempt.start()) return;
        if (!nController(handle, localId)) fail("无法建立控制通道");
    }

    private void join() {
        if (secret == null || closed.get() || !attempt.requestJoin()) return;
        stage("正在等待电脑验证");
        boolean keepSecretForAutoFallback = routeMode == RouteMode.AUTO && !autoRelayFallback;
        boolean ok = nJoin(handle, secret);
        if (!ok) {
            forgetPassword();
            fail("无法发起远程连接");
            return;
        }
        if (keepSecretForAutoFallback) {
            cancel(directFallbackDeadline);
            directFallbackDeadline = later(AUTO_DIRECT_TIMEOUT_MS, this::fallbackToRelay);
        } else {
            forgetPassword();
        }
    }

    private void fallbackFromBypass() {
        if (closed.get() || transportUp || bypassFallbackTried) return;
        bypassFallbackTried = true;
        directNetwork.release();
        cancel(deadline);
        deadline = null;
        activeEpoch++;
        long old = handle;
        handle = 0;
        synchronized (vsyncLock) { vsyncHandle = 0; }
        synchronized (fileSendLock) { fileSendHandle = 0; }
        if (old != 0) {
            releaseInput();
            nWindow(old, null, ++generation);
            nClose(old);
        }
        registered = false;
        localId = null;
        stage("当前 VPN 限制绕过，正在改用系统网络");
        final int targetMode = autoRelayFallback
                ? RouteMode.RELAY
                : (routeMode == RouteMode.AUTO ? RouteMode.DIRECT : routeMode);
        deadline = later(250, () -> {
            if (!closed.get() && !transportUp) openEngine(targetMode);
        });
    }

    private void fallbackToRelay() {
        if (closed.get() || transportUp || autoRelayFallback ||
                routeMode != RouteMode.AUTO || secret == null) {
            return;
        }
        autoRelayFallback = true;
        cancel(directFallbackDeadline);
        directFallbackDeadline = null;
        cancel(deadline);
        deadline = null;
        cancel(refresh);
        refresh = null;
        activeEpoch++;
        long old = handle;
        handle = 0;
        synchronized (vsyncLock) { vsyncHandle = 0; }
        synchronized (fileSendLock) { fileSendHandle = 0; }
        if (old != 0) {
            releaseInput();
            nWindow(old, null, ++generation);
            nClose(old);
        }
        registered = false;
        unresponsive = false;
        encrypted = false;
        localId = null;
        latestNetwork = NetworkStats.parse(null);
        earlyInfo = null;
        rtt = -1;
        codec = "";
        path = "";
        ui(() -> listener.transportStats(-1, -1, -1));
        stage("直连未通，正在切换中继");
        deadline = later(350, () -> {
            if (!closed.get() && !transportUp) openEngine(RouteMode.RELAY);
        });
    }

    private void connection(int status) {
        if (status == 1) {
            if (transportUp) return;
            transportUp = true;
            cancel(directFallbackDeadline);
            directFallbackDeadline = null;
            forgetPassword();
            cancel(deadline);
            deadline = later(8000, () -> fail("无法确认加密通道，请检查电脑端版本"));
            ready();
        } else if (status == 0 || status == 2) {
            if (!transportUp) stage("正在建立加密连接");
        } else {
            if (status == 4 && routeMode == RouteMode.AUTO && !autoRelayFallback && !transportUp) {
                fallbackToRelay();
                return;
            }
            cancel(directFallbackDeadline);
            directFallbackDeadline = null;
            if (status == 6 && usingSavedAccess) uiRejectedAccess();
            fail(switch (status) {
                case 3 -> "远程连接已断开";
                case 4 -> switch (routeMode) {
                    case RouteMode.RELAY -> "中继连接失败，请检查网络或服务器设置";
                    case RouteMode.DIRECT -> "直连失败，请切换为自动或中继后重试";
                    default -> "无法建立连接，请检查网络或服务器设置";
                };
                case 5 -> "电脑端已结束连接";
                case 6 -> "远端密码错误";
                case 7 -> "找不到该设备 ID";
                case 8 -> unresponsive ? "电脑未响应，请确认被控端在线" : "远端当前不可用";
                case 9 -> "中继不可用，请检查服务器配置";
                default -> "连接已结束";
            });
        }
    }

    private void network(int mode, int rtt, boolean secure, String details) {
        // The first ICE pair notification can precede the DTLS handshake.
        if (encrypted && !secure) {
            fail("加密通道已中断");
            return;
        }
        encrypted = secure;
        if (mode == 0) path = "直连";
        else if (mode == 1) path = "中继";
        else if (mode == 3) path = "局域网";
        else if (mode == 4) path = "P2P";
        if (rtt >= 0 || !connected) this.rtt = rtt;
        NetworkStats stats = NetworkStats.parse(details);
        latestNetwork = stats;
        files.setMediaPressure(lastPresentedFps >= 15 || stats.videoLoss >= 0.01f || this.rtt >= 50);
        if (!stats.decoder.isEmpty()) codec = stats.decoder;
        if (stats.videoBps > 0 || stats.videoPackets > 0 || !connected) {
            if (stats.videoBps >= 0 && stats.videoPackets >= 0) {
                long bps = stats.videoBps, packets = stats.videoPackets;
                float loss = stats.videoLoss;
                ui(() -> listener.transportStats(bps, packets, loss));
            }
        }
        ready();
    }

    private void ready() {
        if (connected || !transportUp || !encrypted || closed.get()) return;
        if (!send(SYSTEM, Payloads.hello(devicePublicKey))) return;
        connected = true;
        cancel(deadline);
        ui(listener::connected);
        startSampling();
        if (earlyInfo != null) {
            host(earlyInfo);
            earlyInfo = null;
        }
        if (output != null) waitForPicture(0);
    }

    private void startSampling() {
        cancel(ticker);
        sampleStart = SystemClock.elapsedRealtime();
        nFrames(handle);
        nPresented(handle);
        lastPresentedFps = 0;
        tick(-1, 0);
    }

    private void tick(int decoded, int displayed) {
        final int delay = rtt;
        final String route = path, backend = codec;
        final int surface = generation;
        final NetworkStats snapshot = latestNetwork;
        ui(() -> {
            if (surface != generation) return;
            // Publish the pair together even if the main thread missed a tick.
            lastPresentedFps = displayed;
            listener.presentationTotals(snapshot.pendingReplaced, snapshot.submitFailed);
            listener.stats(decoded, delay, route, backend);
        });
        ticker = later(1000, () -> {
            long now = SystemClock.elapsedRealtime();
            int frames = nFrames(handle);
            int swapped = nPresented(handle);
            long elapsed = Math.max(1, now - sampleStart);
            int measured = Math.round(frames * 1000f / elapsed);
            sampleStart = now;
            int measuredFps = Math.round(frames * 1000f / elapsed);
            String audioLine = nAudioStats(handle);
            if (audioLine != null && !audioLine.isEmpty()) Log.i("SailframeAudio", audioLine);
            files.setMediaPressure(measuredFps >= 15 || latestNetwork.videoLoss >= 0.01f || rtt >= 50);
            tick(measuredFps, Math.round(swapped * 1000f / elapsed));
        });
    }

    private void control(JSONObject event) throws JSONException {
        String type = event.optString("type");
        if ("sailframe_approval_pending".equals(type)) {
            // Only the first prompt before host_info may suspend the first-frame watchdog.
            if (connected && !windows && !presented && approvalDeadline == null) {
                cancel(refresh);
                approvalDeadline = later(35000, () -> fail("等待电脑允许连接超时，请重新连接"));
                ui(listener::approvalPending);
            }
            return;
        }
        if ("device_trust_challenge".equals(type) || "device_trust_rejected".equals(type)) {
            if ("device_trust_rejected".equals(type)) {
                fail("电脑未接受这台平板的可信身份，请重新连接");
                return;
            }
            answerDeviceTrustChallenge(event);
            return;
        }
        if ("privacy_screen_state".equals(type)) {
            boolean enabled = event.optBoolean("enabled");
            boolean accepted = event.optBoolean("accepted", true);
            ui(() -> listener.privacyScreenChanged(enabled, accepted));
            return;
        }
        if ("audio_state".equals(type)) {
            boolean enabled = event.optBoolean("audio_enabled");
            boolean muted = event.optBoolean("host_muted");
            boolean accepted = event.optBoolean("accepted", true);
            ui(() -> listener.audioStateChanged(enabled, muted, accepted));
            return;
        }
        if ("power_state".equals(type)) {
            String action = event.optString("action");
            boolean accepted = event.optBoolean("accepted", false);
            ui(() -> listener.powerStateChanged(action, accepted));
            return;
        }
        switch (event.optInt("type", -1)) {
            case 3 -> {
                JSONObject info = event.getJSONObject("host_info");
                if (connected) host(info);
                else earlyInfo = info;
            }
            case 12 -> {
                JSONObject result = event.getJSONObject("video_settings");
                var request = videoRequests.waiting();
                if (request == null || request.expired(SystemClock.elapsedRealtime())) return;
                var reply = request.reply(result.opt("request_id"), result.opt("accepted"),
                        result.opt("quality"), result.opt("frame_rate"), result.opt("capture_fps"),
                        result.opt("preference"));
                if (reply != VideoRequests.Reply.IGNORE)
                    finishVideo(request, reply == VideoRequests.Reply.ACCEPTED);
            }
        }
    }

    private void answerDeviceTrustChallenge(JSONObject event) {
        try {
            String hostId = event.getString("host_id");
            String controllerId = event.getString("controller_id");
            String nonce = event.getString("nonce");
            String key = event.getString("public_key");
            if (event.getInt("version") != 1 || !target.equals(hostId) ||
                    !("C-" + localId).equals(controllerId) || !devicePublicKey.equals(key)) {
                fail("电脑返回的可信设备挑战无效");
                return;
            }
            byte[] nonceBytes = Base64.getDecoder().decode(nonce);
            if (nonceBytes.length != 32 || !Base64.getEncoder().encodeToString(nonceBytes).equals(nonce)) {
                fail("电脑返回的可信设备挑战无效");
                return;
            }
            String transcript = Payloads.deviceTrustMessage(hostId, controllerId, nonce, key);
            byte[] signature = vault.signDeviceTrust(transcript);
            try {
                if (!nSend(handle, SYSTEM, Payloads.deviceTrustProof(nonce, key, signature)))
                    fail("无法提交平板可信身份");
            } finally {
                Arrays.fill(signature, (byte) 0);
            }
        } catch (Exception invalid) {
            fail("无法验证电脑的可信设备挑战");
        }
    }

    private void host(JSONObject info) {
        String platform = info.optString("platform");
        if (!"windows".equalsIgnoreCase(platform)) {
            fail("当前版本仅支持连接 Windows 电脑");
            return;
        }
        // Cursor bitmaps are in desktop pixels, even when the encoder downscales video.
        var displays = info.optJSONArray("displays");
        JSONObject screen = displays == null ? null : displays.optJSONObject(0);
        if (screen != null) {
            int pixels = screen.optInt("right") - screen.optInt("left");
            if (pixels > 0) ui(() -> listener.desktopWidth(pixels));
        }
        boolean touch = info.optBoolean("supports_native_touch");
        if (canTouch != touch) {
            if (!touch) releaseTouch();
            canTouch = touch;
            ui(() -> listener.nativeTouchSupported(touch));
        }
        boolean text = info.optBoolean("supports_text_input");
        if (canText != text) {
            canText = text;
            ui(() -> listener.textSupported(text));
        }
        boolean high = info.optBoolean("supports_high_frame_rate");
        boolean settings = info.optBoolean("supports_video_settings");
        boolean ordered = info.optBoolean("supports_ordered_video_settings");
        boolean capture = info.optBoolean("supports_capture_fps");
        boolean updateVideo = !windows || highRate != high || canChangeVideo != settings
                || exactCapture != capture || orderedVideo != ordered;
        highRate = high;
        canChangeVideo = settings;
        orderedVideo = ordered;
        if (exactCapture != capture) {
            exactCapture = capture;
            ui(() -> listener.captureFpsSupported(capture));
        }
        boolean privacy = info.optBoolean("supports_privacy_screen");
        if (canPrivacyScreen != privacy) {
            canPrivacyScreen = privacy;
            ui(() -> listener.privacyScreenSupported(privacy));
        }
        boolean audio = info.optBoolean("supports_audio");
        if (canAudio != audio) {
            canAudio = audio;
            ui(() -> listener.audioSupported(audio));
        }
        boolean fileTransfer = info.optBoolean("supports_file_transfer");
        if (canFileTransfer != fileTransfer) {
            canFileTransfer = fileTransfer;
            ui(() -> listener.fileTransferSupported(fileTransfer));
        }
        boolean powerControl = info.optBoolean("supports_power_control");
        if (canPowerControl != powerControl) {
            canPowerControl = powerControl;
            ui(() -> listener.powerControlSupported(powerControl));
        }
        org.json.JSONArray rawMacs = info.optJSONArray("wol_macs");
        if (rawMacs != null) {
            java.util.ArrayList<String> validMacs = new java.util.ArrayList<>();
            for (int i = 0; i < rawMacs.length(); i++) {
                String m = rawMacs.optString(i, "");
                if (WakeOnLan.isValidMac(m)) validMacs.add(WakeOnLan.normalizeMac(m));
            }
            if (!validMacs.isEmpty()) {
                java.util.List<String> immutableMacs = java.util.Collections.unmodifiableList(validMacs);
                ui(() -> listener.wolMacs(immutableMacs));
            }
        }
        if (!windows) {
            windows = true;
            if (approvalDeadline != null) {
                cancel(approvalDeadline);
                approvalDeadline = null;
                waitForPicture(0);
            }
            ui(() -> listener.platform("windows"));
        }
        if (updateVideo) applyVideo();
    }

    private void cursor(JSONObject event, boolean imageStream) throws JSONException {
        int type = event.optInt("type", -1);
        if (type == 20) {
            CursorImage image = CursorImage.decode(event);
            if (image != null) ui(() -> listener.cursorImage(image));
        } else if (!imageStream && type == 8) {
            CursorState state = new CursorState(event.getJSONObject("cursor_state"));
            if (!state.follows(lastCursor)) return;
            lastCursor = state;
            ui(() -> listener.cursor(state));
        }
    }

    private static float clamp(float point) {
        return Math.max(0f, Math.min(1f, point));
    }

    private void execute(Runnable task) {
        if (!closed.get()) RTC.execute(() -> { if (!closed.get()) task.run(); });
    }

    private ScheduledFuture<?> later(long millis, Runnable task) {
        return RTC.schedule(() -> { if (!closed.get()) task.run(); }, millis, TimeUnit.MILLISECONDS);
    }

    private static void cancel(ScheduledFuture<?> task) {
        if (task != null) task.cancel(false);
    }

    private void ui(Runnable callback) {
        main.post(() -> { if (!closed.get()) callback.run(); });
    }

    private void stage(String label) {
        ui(() -> listener.stage(label));
    }

    private void forgetPassword() {
        if (secret != null) Arrays.fill(secret, (byte) 0);
        secret = null;
    }

    private void fail(String reason) {
        if (!closed.compareAndSet(false, true)) return;
        main.post(() -> listener.ended(reason));
        RTC.execute(this::dispose);
    }

    @Override public void close() {
        if (closed.compareAndSet(false, true)) RTC.execute(this::dispose);
    }

    private void dispose() {
        activeEpoch++;
        synchronized (vsyncLock) { vsyncHandle = 0; }
        synchronized (fileSendLock) { fileSendHandle = 0; }
        files.close();
        forgetPassword();
        cachedIdentity = null;
        cachedRoots = null;
        cancel(deadline);
        cancel(approvalDeadline);
        cancel(directFallbackDeadline);
        directFallbackDeadline = null;
        cancel(ticker);
        cancel(refresh);
        cancel(videoRetry);
        cancel(videoDeadline);
        output = null;
        lastPresentedFps = 0;
        if (handle == 0) {
            clearMoves();
            directNetwork.release();
            return;
        }
        releaseInput();
        nClose(handle);
        handle = 0;
        directNetwork.release();
    }

    private native long nOpen(String host, int port, String identity, String roots, String target,
                              int quality, int fps, int routeMode, boolean bypassProxy);
    private static native boolean nController(long handle, String localId);
    private static native boolean nJoin(long handle, byte[] password);
    private static native boolean nWindow(long handle, Surface output, int generation);
    private static native void nRefresh(long handle);
    private static native int nFrames(long handle);
    private static native int nPresented(long handle);
    private static native void nDisplayHz(long handle, int hz);
    private static native void nVsync(long handle, long frameTimeNanos);
    private static native void nAudioEnabled(long handle, boolean enabled);
    private static native String nAudioStats(long handle);
    private static native boolean nSend(long handle, int stream, byte[] bytes);
    private static native int nSendResult(long handle, int stream, byte[] bytes);
    private static native void nClose(long handle);
}
