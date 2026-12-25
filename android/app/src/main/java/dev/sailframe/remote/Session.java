package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.GradientDrawable;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.util.Log;
import android.view.*;
import android.widget.*;
import dev.sailframe.remote.engine.CursorImage;
import dev.sailframe.remote.engine.CursorState;
import dev.sailframe.remote.engine.Link;
import dev.sailframe.remote.engine.Login;
import dev.sailframe.remote.input.Controls;
import dev.sailframe.remote.input.TouchFrame;
import dev.sailframe.remote.video.StreamSurface;
import java.util.Collections;

/** Session-owned views and resources. Late callbacks cannot act on a new connection. */
final class Session extends FrameLayout
        implements Link.Listener, StreamSurface.Output, Controls.Sink, AutoCloseable {
    private final MainActivity app;
    private final String id;
    private final Ui ui;
    private final Link link;
    private final Controls controls;
    private final StreamSurface video;
    private final DesktopView bounds;
    final SessionOrb orb;
    private final SessionHud hud;
    private final LinearLayout cover;
    private final ProgressBar progress;
    private final TextView message;
    private boolean supportsTouch, supportsText, exactCapture, supportsPrivacyScreen, privacyScreenEnabled,
            autoPrivacyPending, supportsAudio, audioEnabled, hostMuted, supportsFileTransfer,
            supportsPowerControl;
    private java.util.List<String> pendingWolMacs;
    private int width, height;
    private int decoded = -1, latency = -1;
    private long inboundVideoBps = -1, inboundVideoPackets = -1;
    private long pendingReplaced = -1, submitFailed = -1;
    private float inboundVideoLoss = -1;
    private String transport = "", decoder = "";
    private String remoteRate = "等待电脑确认";
    private boolean foreground, connected, awaitingApproval, windows, firstSwap, live, closed,
            backgrounded, inPip;
    private PointerIcon hiddenCursor;
    private WifiManager.WifiLock wifiLock;
    private Runnable pendingConnect;

    private final Runnable statsTick = new Runnable() {
        @Override public void run() {
            if (closed || !live) return;
            refreshHud();
            app.sessionInfoChanged();
            postDelayed(this, 1000);
        }
    };

    Session(MainActivity activity, String id) {
        super(activity);
        this.id = id;
        app = activity;
        ui = activity.ui;
        link = new Link(app, this);
        audioEnabled = app.prefs.remoteAudio();
        hostMuted = app.prefs.hostMuted();
        controls = new Controls(this);
        controls.attach(app.getWindow());
        controls.options(app.prefs.tabletFn(), app.prefs.rightAltEsc());
        video = new StreamSurface(app, this);
        bounds = new DesktopView(ui, video, controls);
        bounds.letterbox(this);
        orb = new SessionOrb(ui, this::openMenu);
        hud = new SessionHud(ui);
        cover = ui.column();
        progress = new ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal);
        message = ui.text("准备连接", 19, LIGHT_BG, true, false);
        acquireWifiLock();

        setMotionEventSplittingEnabled(false);
        setBackgroundColor(Color.BLACK);
        buildDisplay();
        buildProgress();
    }

    void showHud(boolean enabled) {
        app.prefs.hud(enabled);
        hud.setVisibility(live && enabled ? VISIBLE : GONE);
        if (live && enabled) refreshHud();
    }

    private void refreshHud() {
        hud.update(transport, video.presentedFps(), latency, inboundVideoBps);
    }

    private void buildDisplay() {
        video.rate(app.prefs.fps());
        addView(bounds, ui.at(MATCH_PARENT, MATCH_PARENT, Gravity.CENTER, 0, 0));
        addView(hud, ui.at(WRAP_CONTENT, WRAP_CONTENT, Gravity.TOP | Gravity.CENTER_HORIZONTAL, 0, 12));
        orb.setVisibility(GONE);
        addView(orb, ui.at(48, 48, Gravity.TOP | Gravity.LEFT, 0, 0));
    }

    private void openMenu() {
        if (live && foreground && !closed) app.floatingMenu();
    }

    @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
        super.onLayout(changed, l, t, r, b);
        orb.place(r - l, b - t);
        hud.clampToParent(r - l, b - t);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && bounds.getWidth() > 0 && bounds.getHeight() > 0) {
            int edgePx = ui.dp(24);
            int maxHeightPx = ui.dp(200);
            int left = bounds.getLeft();
            int top = bounds.getTop();
            int right = bounds.getRight();
            int bottom = bounds.getBottom();
            setSystemGestureExclusionRects(Collections.singletonList(new Rect(
                    Math.max(left, right - edgePx),
                    Math.max(top, bottom - maxHeightPx),
                    right,
                    bottom)));
        }
    }

    @Override public PointerIcon onResolvePointerIcon(MotionEvent event, int pointerIndex) {
        if (!live || !foreground || closed) return super.onResolvePointerIcon(event, pointerIndex);
        if (hiddenCursor == null) {
            hiddenCursor = PointerIcon.getSystemIcon(getContext(), PointerIcon.TYPE_NULL);
        }
        return hiddenCursor;
    }

    private void buildProgress() {
        cover.setGravity(Gravity.CENTER);
        cover.setBackground(new GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] {0xff0e2233, 0xff07131e}));
        ui.add(cover, ui.mark(R.drawable.sail, LIGHT_BG, 0), 106, 106, 0);

        message.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        ui.add(cover, message, WRAP_CONTENT, WRAP_CONTENT, 6);
        progress.setIndeterminate(true);
        tintProgress(app.prefs.routeMode() == RouteMode.RELAY ? TERRACOTTA : SKY);
        ui.add(cover, progress, 152, 14, 18);
        ui.add(cover, ui.text("轻点左下角悬浮球打开远控菜单", 14, NOTE, false, false),
                WRAP_CONTENT, WRAP_CONTENT, 18);
        TextView cancel = ui.text("取消", 16, LIGHT_BG, true, false);
        cancel.setGravity(Gravity.CENTER);
        ui.tapDrawable(cancel, "取消连接", ui.tile(0x22e6eff7, 22, 0x40e6eff7), 22, 0x28ffffff,
                () -> app.end(this, ""));
        ui.add(cover, cancel, 112, 45, 24);
        addView(cover, MATCH_PARENT, MATCH_PARENT);
    }

    private final Runnable timeout = () -> error("等待电脑画面超时，请确认电脑端版本与屏幕采集状态");

    String deviceId() {
        return id;
    }

    String currentRoute() {
        return transport;
    }

    void connect(Login login) {
        ServerProfile profile = app.prefs.profile();
        if (profile == null) {
            error("请先配置信令服务器");
            return;
        }
        postDelayed(timeout, 58000);
        link.connectWith(profile, id, login, app.prefs.quality(),
                app.prefs.fps(), app.prefs.videoPreference(), app.prefs.routeMode(),
                app.prefs.bypassProxy());
        input(app.hasWindowFocus());
    }

    void connectAfter(Login login, long delayMs, String stageLabel) {
        stage(stageLabel);
        pendingConnect = () -> {
            pendingConnect = null;
            if (!closed) connect(login);
        };
        postDelayed(pendingConnect, delayMs);
    }

    void input(boolean on) {
        foreground = on;
        boolean active = on && live && windows && !closed && !inPip;
        controls.active(active);
        bounds.setCaptureAllowed(active);
    }

    boolean dispatchPhysical(KeyEvent event) {
        return controls.dispatch(event);
    }

    boolean live() {
        return live;
    }

    boolean hasConnected() {
        return connected && windows && !closed;
    }

    int streamWidth() {
        return width;
    }

    int streamHeight() {
        return height;
    }

    void suppressMenuDismissClick() {
        bounds.suppressMouseBriefly();
    }

    void requestFit() {
        post(() -> {
            fit(getWidth(), getHeight());
            requestLayout();
        });
    }

    void setBackgrounded(boolean bg) {
        backgrounded = bg;
        if (bg) {
            removeCallbacks(timeout);
            return;
        }
        if (!closed && connected && !firstSwap && !awaitingApproval) {
            stage("正在恢复画面");
            removeCallbacks(timeout);
            postDelayed(timeout, 20000);
            link.refreshPicture();
        }
    }

    void setInPip(boolean pip) {
        inPip = pip;
        if (pip) {
            orb.setVisibility(GONE);
            hud.setVisibility(GONE);
        } else if (live) {
            orb.setVisibility(VISIBLE);
            hud.setVisibility(app.prefs.hud() ? VISIBLE : GONE);
        }
        input(foreground);
        requestFit();
    }

    void video(int quality, int fps, int preference) {
        video.rate(fps);
        remoteRate = "等待电脑确认";
        link.video(quality, fps, preference);
        app.sessionInfoChanged();
    }

    void send(String s) {
        link.text(s);
    }

    void escape() {
        key(27, true);
        key(27, false);
    }

    private void reveal() {
        if (closed || live || !connected || !windows || !firstSwap || width == 0 || height == 0) return;
        live = true;
        removeCallbacks(timeout);
        cover.setVisibility(GONE);
        orb.setVisibility(inPip ? GONE : VISIBLE);
        refreshHud();
        hud.setVisibility(!inPip && app.prefs.hud() ? VISIBLE : GONE);
        removeCallbacks(statsTick);
        postDelayed(statsTick, 1000);
        app.prefs.rememberConnection(id, link.sealedAccess());
        if (pendingWolMacs != null && !pendingWolMacs.isEmpty()) {
            app.prefs.saveWolMacs(id, pendingWolMacs);
        }
        app.onSessionLive(id);
        input(foreground);
    }

    private void tintProgress(int color) {
        progress.setIndeterminateTintList(ColorStateList.valueOf(color));
    }

    @Override
    public void stage(String stage) {
        message.setText(stage);
        if (stage != null) {
            if (stage.contains("中继")) tintProgress(TERRACOTTA);
            else if (stage.contains("直连")) tintProgress(SKY);
        }
    }

    @Override
    public void connected() {
        connected = true;
        awaitFrame();
        reveal();
    }

    @Override
    public void approvalPending() {
        // Link owns the single approval deadline. Do not start a competing display timeout.
        awaitingApproval = true;
        removeCallbacks(timeout);
        Link.Listener.super.approvalPending();
    }

    private void awaitFrame() {
        stage("已连接，正在接收画面");
        removeCallbacks(timeout);
        postDelayed(timeout, 20000);
    }

    @Override
    public void platform(String platform) {
        windows = "windows".equals(platform);
        if (awaitingApproval) {
            awaitingApproval = false;
            awaitFrame();
        }
        reveal();
        input(foreground);
    }

    @Override
    public void nativeTouchSupported(boolean supported) {
        supportsTouch = supported;
        controls.nativeTouch(supported);
        app.sessionInfoChanged();
    }

    @Override
    public void textSupported(boolean supported) {
        supportsText = supported;
        app.sessionInfoChanged();
    }

    boolean supportsText() {
        return supportsText;
    }

    boolean supportsPrivacyScreen() {
        return supportsPrivacyScreen;
    }

    boolean privacyScreenEnabled() {
        return privacyScreenEnabled;
    }

    void togglePrivacyScreen() {
        if (live && !closed && supportsPrivacyScreen) {
            boolean next = !privacyScreenEnabled;
            app.prefs.privacyScreen(next);
            autoPrivacyPending = false;
            link.privacyScreen(next);
        }
    }

    @Override
    public void privacyScreenSupported(boolean supported) {
        supportsPrivacyScreen = supported;
        if (supported && app.prefs.privacyScreen() && !privacyScreenEnabled) {
            autoPrivacyPending = true;
            link.privacyScreen(true);
        }
        app.sessionInfoChanged();
    }

    @Override
    public void privacyScreenChanged(boolean enabled, boolean accepted) {
        boolean previous = privacyScreenEnabled;
        privacyScreenEnabled = enabled;
        app.sessionInfoChanged();
        if (!accepted) {
            autoPrivacyPending = false;
            app.note("当前电脑不支持隐私屏");
        } else if (enabled && autoPrivacyPending) {
            autoPrivacyPending = false;
            app.note("已自动开启电脑隐私屏");
        } else if (!enabled && previous && app.prefs.privacyScreen()) {
            app.note("电脑端已退出隐私屏");
        } else if (enabled != previous) {
            app.note(enabled ? "电脑隐私屏已开启" : "电脑隐私屏已关闭");
        }
    }

    boolean supportsFileTransfer() {
        return supportsFileTransfer;
    }

    void sendFile(android.net.Uri uri) {
        if (!closed && supportsFileTransfer) link.sendFile(uri);
    }

    void cancelFileTransfer(int id) {
        link.cancelFileTransfer(id);
    }

    java.util.List<dev.sailframe.remote.engine.FileTransfer.TransferItem> fileTransfers() {
        return link.fileTransfers();
    }

    @Override
    public void fileTransferSupported(boolean supported) {
        supportsFileTransfer = supported;
        app.sessionInfoChanged();
    }

    @Override
    public void fileTransfersChanged(java.util.List<dev.sailframe.remote.engine.FileTransfer.TransferItem> items) {
        app.sessionInfoChanged();
    }

    @Override
    public void fileReceived(String name, android.net.Uri uri) {
        app.note("已收到文件：" + name);
        app.sessionInfoChanged();
    }

    boolean supportsAudio() {
        return supportsAudio;
    }

    boolean audioEnabled() {
        return audioEnabled;
    }

    boolean hostMuted() {
        return hostMuted;
    }

    void setAudioEnabled(boolean enabled) {
        if (closed || !supportsAudio) return;
        audioEnabled = enabled;
        app.prefs.remoteAudio(enabled);
        link.audioControl(enabled, hostMuted);
        app.sessionInfoChanged();
    }

    void setHostMuted(boolean muted) {
        if (closed || !supportsAudio) return;
        hostMuted = muted;
        app.prefs.hostMuted(muted);
        link.audioControl(audioEnabled, muted);
        app.sessionInfoChanged();
    }

    @Override
    public void audioSupported(boolean supported) {
        supportsAudio = supported;
        if (supported) {
            link.audioControl(audioEnabled, hostMuted);
        }
        app.sessionInfoChanged();
    }

    @Override
    public void audioStateChanged(boolean enabled, boolean muted, boolean accepted) {
        boolean prevAudio = audioEnabled;
        boolean prevMuted = hostMuted;
        audioEnabled = enabled;
        hostMuted = muted;
        app.prefs.remoteAudio(enabled);
        app.prefs.hostMuted(muted);
        app.sessionInfoChanged();
        if (!accepted) {
            app.note("当前电脑不支持该声音控制");
        } else if (muted != prevMuted) {
            app.note(muted ? "被控端声音已关闭" : "被控端声音已开启");
        } else if (enabled != prevAudio) {
            app.note(enabled ? "控制端声音已开启" : "控制端声音已关闭");
        }
    }

    boolean supportsPowerControl() {
        return supportsPowerControl;
    }

    void powerControl(String action) {
        if (live && !closed && supportsPowerControl) link.powerControl(action);
    }

    @Override
    public void powerControlSupported(boolean supported) {
        supportsPowerControl = supported;
        app.sessionInfoChanged();
    }

    @Override
    public void wolMacs(java.util.List<String> macs) {
        pendingWolMacs = macs;
        if (live) app.prefs.saveWolMacs(id, macs);
    }

    @Override
    public void powerStateChanged(String action, boolean accepted) {
        if (!accepted) {
            app.note("电脑拒绝了电源操作");
            return;
        }
        String note = switch (action == null ? "" : action) {
            case "lock" -> "已锁定电脑";
            case "restart" -> "电脑正在重启…";
            case "shutdown" -> "电脑正在关机…";
            default -> "电源指令已执行";
        };
        app.note(note);
    }

    @Override
    public void captureFpsSupported(boolean supported) {
        exactCapture = supported;
    }

    @Override
    public void frame(int w, int h) {
        if (w <= 0 || h <= 0) return;
        if (width != w || height != h) {
            width = w;
            height = h;
            video.streamSize(w, h);
            fit(getWidth(), getHeight());
            app.updatePipParams();
        }
        reveal();
    }

    private void fit(int w, int h) {
        if (width <= 0 || height <= 0 || w <= 0 || h <= 0) return;
        LayoutParams p = (LayoutParams) bounds.getLayoutParams();
        float scale = Math.min((float) w / width, (float) h / height);
        int fittedWidth = Math.max(1, Math.round(width * scale));
        int fittedHeight = Math.max(1, Math.round(height * scale));
        if (p.width != fittedWidth || p.height != fittedHeight) {
            controls.release();
            p.width = fittedWidth;
            p.height = fittedHeight;
            bounds.setLayoutParams(p);
        }
        if (fittedWidth + 1 >= w && fittedHeight + 1 >= h) bounds.releaseCapture();
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        int w = MeasureSpec.getSize(widthMeasureSpec);
        int h = MeasureSpec.getSize(heightMeasureSpec);
        if (width > 0 && height > 0 && w > 0 && h > 0) {
            LayoutParams p = (LayoutParams) bounds.getLayoutParams();
            float scale = Math.min((float) w / width, (float) h / height);
            int fittedWidth = Math.max(1, Math.round(width * scale));
            int fittedHeight = Math.max(1, Math.round(height * scale));
            if (p.width != fittedWidth || p.height != fittedHeight) {
                p.width = fittedWidth;
                p.height = fittedHeight;
            }
        }
        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        fit(w, h);
    }

    @Override
    public void desktopWidth(int pixels) {
        bounds.desktopWidth(pixels);
    }

    @Override
    public void cursorImage(CursorImage image) {
        bounds.store(image);
    }

    @Override
    public void cursor(CursorState state) {
        bounds.synchronize(state);
    }

    @Override
    public void presentationTotals(long pendingReplaced, long submitFailed) {
        this.pendingReplaced = pendingReplaced;
        this.submitFailed = submitFailed;
    }

    @Override
    public void stats(int fps, int rtt, String path, String codec) {
        decoded = fps;
        latency = rtt;
        transport = path;
        decoder = codec;
        orb.route(path);
        if (!live) {
            if ("中继".equals(path)) tintProgress(TERRACOTTA);
            else if ("P2P".equals(path)) tintProgress(AZURE);
            else if ("局域网".equals(path) || "直连".equals(path)) tintProgress(SKY);
        }
        var display = getDisplay();
        var mode = display == null ? null : display.getMode();
        int panelHz = mode != null ? Math.round(mode.getRefreshRate())
                : (display == null ? 0 : Math.round(display.getRefreshRate()));
        Log.i("SailframeFPS", fpsDiagnosticLine(fps, panelHz));
        refreshHud();
        app.sessionInfoChanged();
    }

    String fpsDiagnosticLine(int decodedFps, int panelHz) {
        return "decoded_fps=" + decodedFps + " stream_width=" + width + " stream_height=" + height
                + " surface_swap_fps=" + video.presentedFps() + " target_fps=" + app.prefs.fps()
                + " panel_hz=" + panelHz + " rx_video_bps=" + inboundVideoBps
                + " rx_video_packets=" + inboundVideoPackets + " rx_video_loss=" + inboundVideoLoss
                + " pending_replaced_total=" + pendingReplaced + " submit_failed_total=" + submitFailed
                + " codec=" + decoder + " route=" + transport + " rtt_ms=" + latency;
    }

    @Override
    public void transportStats(long videoBps, long videoPackets, float videoLoss) {
        inboundVideoBps = videoBps;
        inboundVideoPackets = videoPackets;
        inboundVideoLoss = videoLoss;
        refreshHud();
        app.sessionInfoChanged();
    }

    void report(NetworkPanel panel) {
        panel.update(transport, latency, width, height, decoded, video.presentedFps(), decoder,
                inboundVideoBps, inboundVideoPackets, inboundVideoLoss);
    }

    String rateDetails() {
        String incoming = decoded < 0 ? "—" : String.valueOf(decoded);
        return remoteRate + "  ·  解码 " + incoming + "  ·  送屏 " + video.presentedFps();
    }

    @Override
    public void videoApplied(int quality, int fps, boolean accepted) {
        remoteRate = accepted ? (exactCapture ? "采集上限 " : "电脑已确认 ") + fps + " FPS" : "电脑未确认";
        app.sessionInfoChanged();
        if (!accepted) app.note("平板已设上限，电脑未确认画质和帧率");
    }

    private void hideForSurfaceLoss() {
        bounds.setCaptureAllowed(false);
        controls.active(false);
        firstSwap = false;
        live = false;
        removeCallbacks(statsTick);
        hud.setVisibility(GONE);
        orb.setVisibility(GONE);
        cover.setVisibility(VISIBLE);
        removeCallbacks(timeout);
        if (!awaitingApproval && !backgrounded) {
            stage("正在恢复画面");
            postDelayed(timeout, 20000);
        }
    }

    @Override
    public void surface(Surface surface, Runnable done) {
        if (surface == null && !closed) hideForSurfaceLoss();
        link.surface(surface, done);
    }

    @Override
    public void detachSync() {
        if (!closed) hideForSurfaceLoss();
        link.detachSurfaceSync();
    }

    @Override
    public void displayHz(int hz) {
        link.setDisplayHz(hz);
    }

    @Override
    public void onVsync(long frameTimeNanos) {
        link.vsync(frameTimeNanos);
    }

    @Override
    public int directPresentedFps() {
        return link.presentedFps();
    }

    @Override
    public void presented() {
        firstSwap = true;
        reveal();
    }

    @Override
    public void savedAccessRejected() {
        if (!closed) app.prefs.forgetAccess(id);
    }

    @Override
    public void ended(String reason) {
        app.end(this, reason);
    }

    @Override
    public void error(String reason) {
        app.end(this, reason);
    }

    @Override
    public void key(int vk, boolean down) {
        link.key(vk, down);
    }

    @Override
    public void pointer(float x, float y, int flag, int wheel) {
        link.pointer(x, y, flag, wheel);
    }

    @Override public void deviceRemoved(int id) {
        bounds.deviceRemoved(id);
    }

    @Override
    public void touch(TouchFrame frame) {
        link.touch(frame);
    }

    private void acquireWifiLock() {
        try {
            WifiManager wifi = (WifiManager) app.getApplicationContext().getSystemService(android.content.Context.WIFI_SERVICE);
            if (wifi == null) return;
            @SuppressWarnings("deprecation")
            int mode = Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q
                    ? WifiManager.WIFI_MODE_FULL_LOW_LATENCY
                    : WifiManager.WIFI_MODE_FULL_HIGH_PERF;
            WifiManager.WifiLock lock = wifi.createWifiLock(mode, "Sailframe:LowLatency");
            lock.setReferenceCounted(false);
            lock.acquire();
            wifiLock = lock;
        } catch (RuntimeException ignored) {
        }
    }

    private void releaseWifiLock() {
        WifiManager.WifiLock lock = wifiLock;
        wifiLock = null;
        if (lock == null) return;
        try {
            if (lock.isHeld()) lock.release();
        } catch (RuntimeException ignored) {
        }
    }

    @Override
    public void close() {
        if (closed) return;
        closed = true;
        if (pendingConnect != null) {
            removeCallbacks(pendingConnect);
            pendingConnect = null;
        }
        removeCallbacks(timeout);
        removeCallbacks(statsTick);
        releaseWifiLock();
        controls.close();
        video.close();
        link.close();
    }
}
