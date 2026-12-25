package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.Manifest;
import android.app.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.os.*;
import android.provider.Settings;
import android.text.InputType;
import android.view.*;
import android.view.inputmethod.InputMethodManager;
import android.widget.*;
import dev.sailframe.remote.engine.Login;
import dev.sailframe.remote.input.Controls;

public final class MainActivity extends Activity {
    private static final int REQ_PICK_FILES = 701;
    private static final int REQ_NOTIF_PERMISSION = 702;
    private static final int REQ_IMPORT_SERVERS = 703;
    private static final int MAX_SERVER_JSON_BYTES = 64 * 1024;
    Ui ui;
    ConnectionSettings prefs;
    private Home home;
    private Session session;
    private Dialog dialog;
    private SessionOrb menuAnchor;
    private boolean resumed;
    private boolean pickingFile;
    private Runnable unregisterBack, refreshPanel;
    private final BackgroundResume backgroundResume = new BackgroundResume();

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (Build.VERSION.SDK_INT >= 30) getWindow().setDecorFitsSystemWindows(false);
        applyCutoutMode();
        getWindow().setBackgroundDrawable(new ColorDrawable(0xff1a1a3e));
        ui = new Ui(this);
        prefs = new ConnectionSettings(this);
        home = new Home(this);
        setContentView(home);
        setSessionBars(false);
    }

    @Override
    public void onConfigurationChanged(Configuration config) {
        super.onConfigurationChanged(config);
        home.requestLayout();
        home.requestApplyInsets();
        if (session != null) session.requestFit();
        if (menuAnchor != null) dismiss();
        else sizeDialog();
    }

    private void applyCutoutMode() {
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            int mode = Build.VERSION.SDK_INT >= 30
                    ? WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                    : WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            if (lp.layoutInDisplayCutoutMode != mode) {
                lp.layoutInDisplayCutoutMode = mode;
                getWindow().setAttributes(lp);
            }
        }
    }

    private void setSessionBars(boolean live) {
        applyCutoutMode();
        Window w = getWindow();
        w.getDecorView().setPointerIcon(live ? PointerIcon.getSystemIcon(this, PointerIcon.TYPE_NULL) : null);
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController ctl = w.getInsetsController();
            if (ctl == null) return;
            int light = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                    | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
            ctl.setSystemBarsAppearance(0, light);
            if (live) {
                ctl.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                ctl.hide(WindowInsets.Type.systemBars());
            } else
                ctl.show(WindowInsets.Type.systemBars());
        } else {
            w.getDecorView().setSystemUiVisibility(live
                            ? View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                                    | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                            : 0);
        }
    }

    void start(String device, Login login) {
        if (session != null || !resumed) return;
        backgroundResume.cancel();
        getSystemService(InputMethodManager.class).hideSoftInputFromWindow(home.getWindowToken(), 0);
        showSession(new Session(this, device));
        session.connect(login);
    }

    void showSession(Session next) {
        session = next;
        home.stopVideo();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
                | WindowManager.LayoutParams.FLAG_SECURE);
        setContentView(session);
        setSessionBars(true);
        if (Build.VERSION.SDK_INT >= 33) {
            android.window.OnBackInvokedCallback callback = this::onSessionBack;
            var dispatcher = getOnBackInvokedDispatcher();
            dispatcher.registerOnBackInvokedCallback(
                    android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT, callback);
            unregisterBack = () -> dispatcher.unregisterOnBackInvokedCallback(callback);
        }
    }

    void onSessionLive(String deviceId) {
        SessionService.start(this, deviceId, () -> end(session, ""));
        if (Build.VERSION.SDK_INT >= 33 && !prefs.notificationPrompted()
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                        != PackageManager.PERMISSION_GRANTED) {
            prefs.markNotificationPrompted();
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS},
                    REQ_NOTIF_PERMISSION);
        }
        updatePipParams();
    }

    private boolean supportsPip() {
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.O
                && getPackageManager().hasSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE);
    }

    private PictureInPictureParams buildPipParams() {
        int w = session == null ? 0 : session.streamWidth();
        int h = session == null ? 0 : session.streamHeight();
        PictureInPictureParams.Builder builder = new PictureInPictureParams.Builder()
                .setAspectRatio(PipHelper.aspectRatio(w, h));
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            builder.setAutoEnterEnabled(prefs.autoPip() && session != null && session.hasConnected());
            builder.setSeamlessResizeEnabled(false);
        }
        return builder.build();
    }

    void updatePipParams() {
        if (!supportsPip()) return;
        try {
            setPictureInPictureParams(buildPipParams());
        } catch (RuntimeException ignored) {
        }
    }

    private void enterFloatingWindow() {
        if (!supportsPip() || session == null) return;
        dismiss();
        try {
            enterPictureInPictureMode(buildPipParams());
        } catch (RuntimeException e) {
            note("请在系统设置中允许 Sailframe 开启画中画");
        }
    }

    @Override
    protected void onUserLeaveHint() {
        super.onUserLeaveHint();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O
                && prefs.autoPip() && session != null && session.hasConnected()
                && !pickingFile && !isInPictureInPictureMode()) {
            enterFloatingWindow();
        }
    }

    @Override
    public void onPictureInPictureModeChanged(boolean isInPip, Configuration newConfig) {
        super.onPictureInPictureModeChanged(isInPip, newConfig);
        if (isInPip) dismiss();
        if (session != null) {
            session.setInPip(isInPip);
            session.requestFit();
        }
        setSessionBars(session != null && !isInPip);
        updateInput();
    }

    void end(Session source, String status) {
        if (session == null || source != session) return;
        boolean canAutoResume = !resumed && source.hasConnected() && status != null && !status.isEmpty()
                && !prefs.access(source.deviceId()).isEmpty();
        String resumeId = source.deviceId();
        SessionService.stop(this);
        session = null;
        if (canAutoResume) backgroundResume.arm(resumeId, SystemClock.elapsedRealtime());
        else backgroundResume.cancel();
        if (unregisterBack != null) {
            unregisterBack.run();
            unregisterBack = null;
        }
        dismiss();
        source.close();
        updatePipParams();
        if (isFinishing() || isDestroyed()) return;
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
                | WindowManager.LayoutParams.FLAG_SECURE);
        home.showConnection();
        home.error(status);
        setContentView(home);
        setSessionBars(false);
        if (resumed) home.startVideo();
    }

    private void updateInput() {
        if (session != null) session.input(resumed && hasWindowFocus() && dialog == null);
    }

    @Override
    public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus && session != null && dialog == null) setSessionBars(true);
        updateInput();
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        return (session != null && session.dispatchPhysical(event)) || super.dispatchKeyEvent(event);
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (session != null) session.setBackgrounded(false);
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        pickingFile = false;
        if (session == null) {
            String resumeId = backgroundResume.consumeIfReady(SystemClock.elapsedRealtime());
            String saved = resumeId != null ? prefs.access(resumeId) : "";
            if (resumeId != null && !saved.isEmpty() && prefs.profile() != null) {
                start(resumeId, Login.saved(saved));
                note("正在恢复连接…");
            } else {
                home.startVideo();
            }
        } else {
            updatePipParams();
        }
        updateInput();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_IMPORT_SERVERS) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                importServersFromUri(data.getData());
            }
            return;
        }
        if (requestCode != REQ_PICK_FILES) return;
        pickingFile = false;
        if (resultCode != RESULT_OK || data == null || session == null) return;
        ClipData clip = data.getClipData();
        if (clip != null) {
            for (int i = 0; i < clip.getItemCount(); i++) {
                android.net.Uri uri = clip.getItemAt(i).getUri();
                if (uri != null) session.sendFile(uri);
            }
        } else if (data.getData() != null) {
            session.sendFile(data.getData());
        }
        note("正在发送文件…");
    }

    @Override
    protected void onPause() {
        resumed = false;
        home.stopVideo();
        updateInput();
        super.onPause();
    }

    @Override
    protected void onStop() {
        home.clearSecret();
        if (session != null && !isFinishing() && !isChangingConfigurations()
                && !(Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && isInPictureInPictureMode())) {
            session.setBackgrounded(true);
        }
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        SessionService.stop(this);
        dismiss();
        home.stopVideo();
        if (session != null) session.close();
        super.onDestroy();
    }

    private void onSessionBack() {
        if (session == null) return;
        if (session.live()) {
            if (prefs.autoPip() && supportsPip()) {
                enterFloatingWindow();
            } else {
                moveTaskToBack(true);
            }
        } else {
            end(session, "");
        }
    }

    @Override
    public boolean onKeyUp(int code, KeyEvent event) {
        if (Build.VERSION.SDK_INT < 33 && session != null && code == KeyEvent.KEYCODE_BACK) {
            if (!event.isCanceled()) onSessionBack();
            return true;
        }
        return super.onKeyUp(code, event);
    }

    void note(String s) {
        Toast.makeText(this, s, Toast.LENGTH_SHORT).show();
    }

    private void dismiss() {
        if (dialog != null) dialog.dismiss();
        clearDialog();
    }

    private void clearDialog() {
        if (menuAnchor != null) menuAnchor.expanded(false);
        menuAnchor = null;
        refreshPanel = null;
        dialog = null;
    }

    private void sizeDialog() {
        if (dialog == null) return;
        int width = Build.VERSION.SDK_INT >= 30
                ? getWindowManager().getCurrentWindowMetrics().getBounds().width()
                : getResources().getDisplayMetrics().widthPixels;
        dialog.getWindow().setLayout(Math.min(ui.dp(436), width - ui.dp(30)), WRAP_CONTENT);
    }

    private Dialog panelWindow() {
        if (menuAnchor != null) {
            refreshPanel = null;
            return dialog;
        }
        dismiss();
        Dialog d = new Dialog(this);
        dialog = d;
        updateInput();
        d.requestWindowFeature(Window.FEATURE_NO_TITLE);
        Window w = d.getWindow();
        w.setBackgroundDrawable(session == null
                ? ui.glassTile(DIALOG_TOP, DIALOG_BOT, 22, DIALOG_RIM)
                : ui.tile(LIGHT_BG, 18, 0));
        w.setDimAmount(session == null ? .45f : 0f);
        w.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        if (session != null) {
            menuAnchor = session.orb;
            menuAnchor.expanded(true);
            d.setCanceledOnTouchOutside(true);
            w.setWindowAnimations(0);
            w.addFlags(WindowManager.LayoutParams.FLAG_SECURE);
            w.getDecorView().setPointerIcon(PointerIcon.getSystemIcon(this, PointerIcon.TYPE_ARROW));
        }
        d.setOnDismissListener(ignored -> {
            if (dialog != d) return;
            if (session != null && menuAnchor != null) session.suppressMenuDismissClick();
            clearDialog();
            updateInput();
        });
        return d;
    }

    private LinearLayout panel(String name) {
        return panel(name, 368);
    }

    private LinearLayout panel(String name, int floatingWidth) {
        Dialog d = panelWindow();
        ScrollView scroll = new ScrollView(this);
        scroll.setClipToOutline(true);
        scroll.setVerticalScrollBarEnabled(false);
        LinearLayout body = ui.column();
        int padding = ui.dp(menuAnchor == null ? 25 : 18);
        body.setPadding(padding, ui.dp(menuAnchor == null ? 18 : 10), padding, padding);
        body.setFocusableInTouchMode(true);
        LinearLayout top = ui.row();
        final boolean inSession = menuAnchor != null;
        ui.grow(top, ui.text(name, inSession ? 18 : 23, inSession ? LIGHT_INK : INK, true, !inSession),
                WRAP_CONTENT);
        ui.add(top, inSession
                ? ui.lightIcon(R.drawable.ic_close, "关闭", LIGHT_NOTE, 0, d::dismiss)
                : ui.icon(R.drawable.ic_close, "关闭", NOTE, 0, d::dismiss), 44, 44, 0);
        ui.add(body, top, MATCH_PARENT, WRAP_CONTENT, 0);
        scroll.addView(body, MATCH_PARENT, WRAP_CONTENT);
        d.setContentView(scroll);
        if (menuAnchor == null) sizeDialog();
        else menuAnchor.position(d.getWindow(), ui.dp(floatingWidth), WRAP_CONTENT);
        d.show();
        body.requestFocus();
        return body;
    }

    void settings() {
        LinearLayout body = panel("连接设置");
        ui.add(body, ui.line(R.drawable.ic_server, "服务器", this::server), MATCH_PARENT, 54, 8);
        ui.add(body, ui.line(R.drawable.ic_screen, "画质与帧率", this::picture), MATCH_PARENT, 54, 0);
        ui.add(body, ui.line(R.drawable.ic_type, "实体键盘", this::keyboard), MATCH_PARENT, 54, 0);
        View rule = new View(this);
        rule.setBackgroundColor(LINE);
        ui.add(body, rule, MATCH_PARENT, 1, 9);
        toggle(body, "强制中继", prefs.relay(), on -> {
            prefs.relay(on);
            home.showConnection();
        });
        toggle(body, "连接时自动开启隐私屏", prefs.privacyScreen(), prefs::privacyScreen);
        if (supportsPip()) {
            toggle(body, "切出时自动进入悬浮窗", prefs.autoPip(), on -> {
                prefs.autoPip(on);
                updatePipParams();
            });
        }
        toggle(body, "绕过代理（直连物理网卡）", prefs.bypassProxy(), prefs::bypassProxy);
        if (!prefs.recent().isEmpty()) {
            if (!prefs.wolMacs(prefs.recent()).isEmpty()) {
                ui.add(body, ui.line(R.drawable.ic_monitor, "唤醒电脑（局域网）",
                        this::wakeRecentComputer), MATCH_PARENT, 50, 8);
            }
            ui.add(body, ui.line(R.drawable.ic_recent, "清除连接记录和保存的密码", () -> {
                prefs.forgetRecent();
                home.restore();
                dismiss();
            }), MATCH_PARENT, 50, 12);
        }
    }

    private void wakeRecentComputer() {
        java.util.List<String> macs = prefs.wolMacs(prefs.recent());
        dismiss();
        if (macs.isEmpty()) {
            note("未保存该电脑的网卡地址，请先连接一次");
            return;
        }
        new Thread(() -> {
            boolean ok = dev.sailframe.remote.engine.WakeOnLan.send(macs);
            runOnUiThread(() -> note(ok ? "已发送局域网唤醒信号" : "发送唤醒信号失败，请检查 Wi-Fi"));
        }, "Sailframe-WOL").start();
    }

    private void help(LinearLayout body, String s) {
        TextView t = ui.text(s, 14, NOTE, false);
        t.setLineSpacing(ui.dp(4), 1);
        ui.add(body, t, MATCH_PARENT, WRAP_CONTENT, 2);
    }

    private void toggle(LinearLayout body, String name, boolean initial,
            java.util.function.Consumer<Boolean> change) {
        Switch sw = new Switch(this);
        sw.setText(name);
        sw.setTextSize(16);
        sw.setTextColor(INK);
        int[][] states = {{android.R.attr.state_checked}, {}};
        sw.setThumbTintList(new ColorStateList(states, new int[] {SUN_GOLD, 0xffd4cdd5}));
        sw.setTrackTintList(new ColorStateList(states, new int[] {0x66d4a574, 0x448b7fa0}));
        sw.setChecked(initial);
        sw.setOnCheckedChangeListener((v, on) -> change.accept(on));
        ui.add(body, sw, MATCH_PARENT, 51, 10);
    }

    void server() {
        LinearLayout body = panel("选择服务器");
        ServerSheet.showPicker(this, dialog, body);
    }

    void customServer(ServerProfile editing) {
        LinearLayout body = panel(editing == null ? "添加服务器" : "编辑服务器");
        ServerSheet.showCustom(this, body, editing);
    }

    boolean isDialogShowing(Dialog owner) {
        return dialog == owner && !isFinishing() && !isDestroyed();
    }

    void applyServer(ServerProfile profile) {
        backgroundResume.cancel();
        if (prefs.selectServer(profile)) home.clearSecret();
        home.restore();
        home.error("");
        dismiss();
    }

    void saveCustomServer(String existingId, String name, String host, int port, String caPin) {
        backgroundResume.cancel();
        try {
            prefs.upsertCustomServer(existingId, name, host, port, caPin);
        } catch (IllegalArgumentException invalid) {
            note("服务器配置无效，请检查地址、端口与 CA 指纹");
            return;
        }
        home.clearSecret();
        home.restore();
        home.error("");
        dismiss();
    }

    void deleteCustomServer(String id) {
        backgroundResume.cancel();
        if (prefs.removeCustomServer(id)) {
            home.clearSecret();
            home.restore();
            home.error("");
            note("已删除服务器");
        }
        server();
    }

    void pickImportServersFile() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {"application/json", "text/plain", "*/*"});
        try {
            startActivityForResult(intent, REQ_IMPORT_SERVERS);
        } catch (ActivityNotFoundException e) {
            note("未找到可用的文件选择器");
        }
    }

    private void importServersFromUri(android.net.Uri uri) {
        try (java.io.InputStream in = getContentResolver().openInputStream(uri)) {
            if (in == null) {
                note("无法读取所选配置文件");
                return;
            }
            java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
            byte[] buf = new byte[4096];
            int total = 0;
            int read;
            while ((read = in.read(buf)) >= 0) {
                total += read;
                if (total > MAX_SERVER_JSON_BYTES) {
                    note("配置文件过大（上限 64 KB）");
                    return;
                }
                out.write(buf, 0, read);
            }
            applyImportedServers(out.toString(java.nio.charset.StandardCharsets.UTF_8.name()));
        } catch (Exception e) {
            note("读取配置文件失败");
        }
    }

    void importServersFromClipboard() {
        ClipboardManager cm = getSystemService(ClipboardManager.class);
        if (cm == null || !cm.hasPrimaryClip()) {
            note("剪贴板为空");
            return;
        }
        ClipData clip = cm.getPrimaryClip();
        if (clip == null || clip.getItemCount() == 0) {
            note("剪贴板为空");
            return;
        }
        CharSequence text = clip.getItemAt(0).coerceToText(this);
        if (text == null || text.length() == 0) {
            note("剪贴板中没有文本配置");
            return;
        }
        applyImportedServers(text.toString());
    }

    private void applyImportedServers(String json) {
        int count = prefs.importServersJson(json);
        if (count <= 0) {
            note("未找到有效的服务器配置");
            return;
        }
        backgroundResume.cancel();
        home.clearSecret();
        home.restore();
        home.error("");
        note("已导入 " + count + " 个服务器配置");
        dismiss();
    }

    void exportServersToClipboard() {
        ClipboardManager cm = getSystemService(ClipboardManager.class);
        if (cm == null) {
            note("无法访问剪贴板");
            return;
        }
        cm.setPrimaryClip(ClipData.newPlainText("Sailframe servers.json", prefs.exportServersJson()));
        note("已复制服务器配置 JSON");
    }

    private void keyboard() {
        LinearLayout body = panel("实体键盘");
        toggle(body, "无 Fn 键模式", prefs.tabletFn(), prefs::tabletFn);
        help(body, "快速按 Ctrl + A / C / V / X 发送 F2–F5。需要复制或粘贴时，先按住 Ctrl 再按字母。");
        toggle(body, "右 Alt 作为 Esc", prefs.rightAltEsc(), prefs::rightAltEsc);
        View rule = new View(this);
        rule.setBackgroundColor(LINE);
        ui.add(body, rule, MATCH_PARENT, 1, 12);
        String title = Controls.accessibilityEnabled(this) ? "实体快捷键 · 已启用" : "启用实体快捷键";
        ui.add(body, ui.line(R.drawable.ic_type, title, () -> {
            try {
                dismiss();
                startActivity(new Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS));
            } catch (ActivityNotFoundException e) {
                note("请在系统无障碍设置中启用 Sailframe");
            }
        }), MATCH_PARENT, 54, 9);
        help(body, "若组合键被平板拦截，可在系统无障碍设置中启用 Sailframe。只在前台远控时处理按键。");
    }

    void sessionInfoChanged() {
        if (refreshPanel != null) refreshPanel.run();
    }

    void floatingMenu() {
        Dialog d = panelWindow();
        HorizontalScrollView scroll = new HorizontalScrollView(this);
        scroll.setHorizontalScrollBarEnabled(false);
        scroll.setFillViewport(true);
        LinearLayout menu = ui.row();
        int gap = ui.dp(6);
        menu.setPadding(gap, gap, gap, gap);
        addMenuItem(menu, R.drawable.ic_screen, "画面设置", this::picture);
        addMenuItem(menu, R.drawable.ic_network, "网络状态", this::network);
        boolean showAudio = session != null && session.supportsAudio();
        if (showAudio) {
            addMenuItem(menu, R.drawable.ic_volume_on, "声音设置", this::sound);
        }
        boolean showFiles = session != null && session.supportsFileTransfer();
        if (showFiles) {
            addMenuItem(menu, R.drawable.ic_file, "文件", this::fileTransferPanel);
        }
        boolean showPrivacy = session != null && session.supportsPrivacyScreen();
        LinearLayout privacyItem = null;
        if (showPrivacy) {
            privacyItem = addMenuItem(menu, R.drawable.ic_eye, "隐私屏", null);
        }
        final LinearLayout privacyRef = privacyItem;
        if (privacyRef != null) {
            Runnable syncMenu = () -> {
                boolean on = session != null && session.privacyScreenEnabled();
                styleMenuToggle(privacyRef, on ? R.drawable.ic_hidden : R.drawable.ic_eye,
                        "隐私屏", on, () -> {
                            if (session != null) session.togglePrivacyScreen();
                            dismiss();
                        });
            };
            refreshPanel = syncMenu;
            syncMenu.run();
        }
        addMenuItem(menu, R.drawable.ic_tune, "工具", this::toolsPanel);
        addMenuItem(menu, R.drawable.ic_exit, "断开连接", this::confirmEnd);
        scroll.addView(menu, WRAP_CONTENT, MATCH_PARENT);
        d.setContentView(scroll);
        int count = 4 + (showAudio ? 1 : 0) + (showFiles ? 1 : 0) + (showPrivacy ? 1 : 0);
        menuAnchor.position(d.getWindow(), ui.dp(count * 74 + 16), ui.dp(84));
        d.show();
    }

    private void styleMenuToggle(LinearLayout item, int glyph, String title, boolean active, Runnable action) {
        ImageView icon = (ImageView) item.getChildAt(0);
        TextView label = (TextView) item.getChildAt(1);
        icon.setImageResource(glyph);
        icon.setColorFilter(active ? 0xff0284c7 : LIGHT_INK);
        label.setText(title);
        label.setTextColor(active ? 0xff0284c7 : LIGHT_INK);
        label.setTypeface(Typeface.create("sans-serif", active ? Typeface.BOLD : Typeface.NORMAL));
        ui.lightTap(item, title, active ? 0x180284c7 : 0, 14, action);
    }

    private LinearLayout addMenuItem(LinearLayout menu, int glyph, String label, Runnable action) {
        LinearLayout item = ui.column();
        item.setGravity(Gravity.CENTER);
        item.setMinimumWidth(ui.dp(68));
        item.setPadding(ui.dp(4), 0, ui.dp(4), 0);
        ui.add(item, ui.mark(glyph, LIGHT_INK, 0), 23, 23, 0);
        ui.add(item, ui.text(label, 14, LIGHT_INK, false, false), WRAP_CONTENT, WRAP_CONTENT, 7);
        if (action != null) ui.lightTap(item, label, 0, 14, action);
        ui.grow(menu, item, MATCH_PARENT);
        return item;
    }

    private void fileTransferPanel() {
        if (session == null) return;
        FileTransferPanel filesPanel = new FileTransferPanel(
                ui, panel("文件互传", 320),
                this::pickFilesToSend,
                id -> {
                    if (session != null) session.cancelFileTransfer(id);
                },
                item -> openReceivedFile(item.savedUri));
        refreshPanel = () -> {
            if (session != null) filesPanel.update(session.fileTransfers());
        };
        sessionInfoChanged();
    }

    private void pickFilesToSend() {
        if (session == null || !session.supportsFileTransfer()) return;
        try {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            pickingFile = true;
            startActivityForResult(intent, REQ_PICK_FILES);
        } catch (ActivityNotFoundException e) {
            pickingFile = false;
            note("未找到系统文件选择器");
        }
    }

    private void openReceivedFile(android.net.Uri uri) {
        if (uri == null) return;
        try {
            String mime = getContentResolver().getType(uri);
            Intent intent = new Intent(Intent.ACTION_VIEW);
            intent.setDataAndType(uri, mime != null ? mime : "*/*");
            intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            pickingFile = true;
            startActivity(intent);
        } catch (Exception e) {
            pickingFile = false;
            note("无法打开该文件，请前往 下载/Sailframe 查看");
        }
    }

    private void network() {
        NetworkPanel network = new NetworkPanel(ui, panel("网络状态", 296),
                prefs.routeMode(), prefs.hud(), this::switchRouteMode, session::showHud);
        refreshPanel = () -> session.report(network);
        sessionInfoChanged();
    }

    private void sound() {
        if (session == null || !session.supportsAudio()) return;
        SoundPanel sound = new SoundPanel(ui, panel("声音设置", 296),
                session.audioEnabled(), !session.hostMuted(),
                enabled -> { if (session != null) session.setAudioEnabled(enabled); },
                hostSoundOn -> { if (session != null) session.setHostMuted(!hostSoundOn); });
        refreshPanel = () -> {
            if (session != null) sound.update(session.audioEnabled(), !session.hostMuted());
        };
        sessionInfoChanged();
    }

    private void switchRouteMode(int mode) {
        int targetMode = RouteMode.normalize(mode);
        String route = session == null ? "" : session.currentRoute();
        boolean actualMismatch = session != null && switch (targetMode) {
            case RouteMode.RELAY -> !"中继".equals(route);
            case RouteMode.DIRECT -> !RouteMode.isDirectPath(route);
            default -> "中继".equals(route);
        };
        if (prefs.routeMode() == targetMode && !actualMismatch) return;
        if (session != null && targetMode == RouteMode.AUTO && RouteMode.isDirectPath(route)) {
            prefs.routeMode(targetMode);
            home.showConnection();
            return;
        }
        prefs.routeMode(targetMode);
        home.showConnection();
        if (session == null) return;
        String targetId = session.deviceId();
        String saved = prefs.access(targetId);
        dismiss();
        if (saved.isEmpty()) {
            note("已设为" + RouteMode.label(targetMode) + "，下次重连生效");
            return;
        }
        Session old = session;
        session = null;
        if (unregisterBack != null) {
            unregisterBack.run();
            unregisterBack = null;
        }
        old.close();
        if (resumed && !isFinishing() && !isDestroyed()) {
            Session next = new Session(this, targetId);
            showSession(next);
            next.connectAfter(Login.saved(saved), 800,
                    "正在切换为" + RouteMode.label(targetMode));
        } else if (!isFinishing() && !isDestroyed()) {
            SessionService.stop(this);
            getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
                    | WindowManager.LayoutParams.FLAG_SECURE);
            home.showConnection();
            setContentView(home);
            setSessionBars(false);
            if (resumed) home.startVideo();
        }
    }

    private void toolsPanel() {
        if (session == null) return;
        LinearLayout body = panel("远控工具", 288);
        View text = ui.lightLine(R.drawable.ic_type, "发送文字", this::sendText);
        ui.add(body, text, MATCH_PARENT, 52, 6);
        ui.add(body, ui.lightAction(R.drawable.ic_escape, "发送 Esc", () -> {
            if (session != null) session.escape();
            dismiss();
        }), MATCH_PARENT, 52, 0);

        LinearLayout powerGroup = ui.column();
        View divider = new View(this);
        divider.setBackgroundColor(LIGHT_LINE);
        ui.add(powerGroup, divider, MATCH_PARENT, 1, 8);
        ui.add(powerGroup, ui.lightAction(R.drawable.ic_lock, "锁定电脑", () -> {
            if (session != null) session.powerControl("lock");
            dismiss();
        }), MATCH_PARENT, 52, 4);
        ui.add(powerGroup, ui.lightAction(R.drawable.ic_exit, "重启电脑", () ->
                confirmPowerAction("重启电脑？", "电脑将立即重启，远控连接会断开。", "restart")),
                MATCH_PARENT, 52, 0);
        ui.add(powerGroup, ui.lightAction(R.drawable.ic_exit, "关闭电脑", () ->
                confirmPowerAction("关闭电脑？", "电脑将立即关机，需手动开机或使用局域网唤醒。", "shutdown")),
                MATCH_PARENT, 52, 0);
        ui.add(body, powerGroup, MATCH_PARENT, WRAP_CONTENT, 0);

        refreshPanel = () -> {
            if (session == null) return;
            text.setVisibility(session.supportsText() ? View.VISIBLE : View.GONE);
            powerGroup.setVisibility(session.supportsPowerControl() ? View.VISIBLE : View.GONE);
        };
        sessionInfoChanged();
    }

    private void confirmPowerAction(String title, String bodyText, String action) {
        LinearLayout body = panel(title, 288);
        TextView t = ui.text(bodyText, 14, LIGHT_NOTE, false, false);
        t.setLineSpacing(ui.dp(4), 1);
        ui.add(body, t, MATCH_PARENT, WRAP_CONTENT, 2);
        ui.add(body, ui.lightButton("确认执行", () -> {
            if (session != null) session.powerControl(action);
            dismiss();
        }), MATCH_PARENT, 52, 20);
    }

    private void picture() {
        final boolean inSession = session != null;
        LinearLayout body = panel("画质与帧率");
        if (inSession) {
            TextView rates = ui.text("", 14, LIGHT_NOTE, false, false);
            ui.add(body, rates, MATCH_PARENT, WRAP_CONTENT, 2);
            refreshPanel = () -> rates.setText(session.rateDetails());
            sessionInfoChanged();
        }
        new PicturePanel(this, body, inSession);
    }

    void applyPicture(int quality, int fps, int preference) {
        prefs.picture(quality, fps, preference);
        if (session != null) {
            session.video(quality, fps, preference);
        }
        dismiss();
    }

    private void sendText() {
        LinearLayout body = panel("发送文字");
        EditText text = ui.edit("输入要发送到电脑的文字",
                InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS, 4096, 16);
        text.setTextColor(LIGHT_INK);
        text.setHintTextColor(LIGHT_MUTED);
        text.setSingleLine(false);
        text.setMaxLines(5);
        ui.add(body, ui.lightField(text), MATCH_PARENT, 116, 14);
        ui.add(body, ui.lightButton("发送", () -> {
            if (text.length() == 0) {
                text.setError("请先输入文字");
                return;
            }
            if (session != null) session.send(text.getText().toString());
            text.getText().clear();
            dismiss();
        }), MATCH_PARENT, 52, 21);
        dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE
                | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        text.requestFocus();
    }

    private void confirmEnd() {
        LinearLayout body = panel("断开连接？", 276);
        TextView t = ui.text("电脑上的程序会继续运行。", 14, LIGHT_NOTE, false, false);
        t.setLineSpacing(ui.dp(4), 1);
        ui.add(body, t, MATCH_PARENT, WRAP_CONTENT, 2);
        ui.add(body, ui.lightButton("断开连接", () -> end(session, "")), MATCH_PARENT, 52, 20);
    }
}
