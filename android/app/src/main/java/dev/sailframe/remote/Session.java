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
import java.util.StringJoiner;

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
    private boolean supportsTouch, supportsText, exactCapture, supportsPrivacyScreen, privacyScreenEnabled;
    private int width, height;
    private int decoded = -1, latency = -1;
    private long inboundVideoBps = -1, inboundVideoPackets = -1;
    private float inboundVideoLoss = -1;
    private String transport = "", decoder = "";
    private String remoteRate = "等待电脑确认";
    private boolean foreground, connected, awaitingApproval, windows, firstSwap, live, closed;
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
        postDelayed(timeout, 58000);
        link.connectWith(app.prefs.profile(), id, login, app.prefs.quality(),
                app.prefs.fps(), app.prefs.videoPreference(), app.prefs.routeMode());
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
        controls.active(on && live && windows && !closed);
    }

    boolean dispatchPhysical(KeyEvent event) {
        return controls.dispatch(event);
    }

    boolean live() {
        return live;
    }

    void video(int quality, int fps) {
        video(quality, fps, app.prefs.videoPreference());
    }

    void video(int quality, int fps, int preference) {
        video.rate(fps);
        remoteRate = "等待电脑确认";
        link.video(quality, fps, preference);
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
        orb.setVisibility(VISIBLE);
        refreshHud();
        hud.setVisibility(app.prefs.hud() ? VISIBLE : GONE);
        removeCallbacks(statsTick);
        postDelayed(statsTick, 1000);
        app.prefs.rememberConnection(id, link.sealedAccess());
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
            link.privacyScreen(!privacyScreenEnabled);
        }
    }

    @Override
    public void privacyScreenSupported(boolean supported) {
        supportsPrivacyScreen = supported;
        app.sessionInfoChanged();
    }

    @Override
    public void privacyScreenChanged(boolean enabled, boolean accepted) {
        boolean previous = privacyScreenEnabled;
        privacyScreenEnabled = enabled;
        app.sessionInfoChanged();
        if (!accepted) app.note("当前电脑不支持隐私屏");
        else if (enabled != previous) app.note(enabled ? "电脑隐私屏已开启" : "电脑隐私屏已关闭");
    }

    @Override
    public void captureFpsSupported(boolean supported) {
        exactCapture = supported;
    }

    boolean exactCapture() {
        return exactCapture;
    }

    @Override
    public void frame(int w, int h) {
        if (w <= 0 || h <= 0) return;
        if (width != w || height != h) {
            width = w;
            height = h;
            video.streamSize(w, h);
            fit(getWidth(), getHeight());
        }
        reveal();
    }

    private void fit(int w, int h) {
        if (width <= 0 || height <= 0 || w <= 0 || h <= 0) return;
        LayoutParams p = (LayoutParams) bounds.getLayoutParams();
        // Preserve the desktop's aspect ratio. The unused margins are not part
        // of the remote display and DesktopView clamps pointer hover to its edge.
        float scale = Math.min((float) w / width, (float) h / height);
        int fittedWidth = Math.max(1, Math.round(width * scale));
        int fittedHeight = Math.max(1, Math.round(height * scale));
        if (p.width != fittedWidth || p.height != fittedHeight) {
            controls.release();
            p.width = fittedWidth;
            p.height = fittedHeight;
            bounds.setLayoutParams(p);
        }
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

    String summary() {
        StringJoiner info = new StringJoiner("  ·  ");
        if (!transport.isEmpty()) info.add(transport);
        if (latency >= 0) info.add(latency + " ms");
        if (width > 0) info.add(width + "×" + height);
        info.add("送屏 " + video.presentedFps() + " FPS");
        return supportsTouch ? info.toString() : info + "\n电脑未提供原生触控";
    }

    String rateDetails() {
        String incoming = decoded < 0 ? "—" : String.valueOf(decoded);
        return remoteRate + "  ·  解码 " + incoming + "  ·  送屏 " + video.presentedFps();
    }

    @Override
    public void videoApplied(int quality, int fps, boolean accepted) {
        remoteRate = accepted ? (exactCapture ? "采集上限 " : "电脑已确认 ") + fps + " FPS" : "电脑未确认";
        if (!accepted) app.note("平板已设上限，电脑未确认画质和帧率");
    }

    private void hideForSurfaceLoss() {
        controls.active(false);
        firstSwap = false;
        live = false;
        removeCallbacks(statsTick);
        hud.setVisibility(GONE);
        orb.setVisibility(GONE);
        cover.setVisibility(VISIBLE);
        if (!awaitingApproval) {
            stage("正在恢复画面");
            removeCallbacks(timeout);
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
