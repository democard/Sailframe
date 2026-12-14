package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.app.*;
import android.content.*;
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
    Ui ui;
    ConnectionSettings prefs;
    private Home home;
    private Session session;
    private Dialog dialog;
    private SessionOrb menuAnchor;
    private boolean resumed;
    private Runnable unregisterBack, refreshPanel;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (Build.VERSION.SDK_INT >= 30) getWindow().setDecorFitsSystemWindows(false);
        getWindow().setBackgroundDrawable(new ColorDrawable(0xff0a1926));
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
        if (menuAnchor != null) dismiss();
        else sizeDialog();
    }

    private void setSessionBars(boolean live) {
        Window w = getWindow();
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

    void end(Session source, String status) {
        if (session == null || source != session) return;
        session = null;
        if (unregisterBack != null) {
            unregisterBack.run();
            unregisterBack = null;
        }
        dismiss();
        source.close();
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
    protected void onResume() {
        super.onResume();
        resumed = true;
        if (session == null) home.startVideo();
        updateInput();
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
        end(session, "已离开远控，连接已断开");
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        dismiss();
        home.stopVideo();
        if (session != null) session.close();
        super.onDestroy();
    }

    private void onSessionBack() {
        if (session == null) return;
        if (session.live())
            showTools();
        else
            end(session, "");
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
        if (!prefs.recent().isEmpty()) {
            ui.add(body, ui.line(R.drawable.ic_recent, "清除连接记录和保存的密码", () -> {
                prefs.forgetRecent();
                home.restore();
                dismiss();
            }), MATCH_PARENT, 50, 12);
        }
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
        sw.setThumbTintList(new ColorStateList(states, new int[] {SUN_GOLD, 0xffcbd8e3}));
        sw.setTrackTintList(new ColorStateList(states, new int[] {0x66f5c982, 0x449bb1c4}));
        sw.setChecked(initial);
        sw.setOnCheckedChangeListener((v, on) -> change.accept(on));
        ui.add(body, sw, MATCH_PARENT, 51, 10);
    }

    void server() {
        LinearLayout body = panel("选择服务器");
        ServerSheet.showPicker(this, dialog, body);
    }

    void customServer() {
        LinearLayout body = panel("自定义服务器");
        ServerSheet.showCustom(this, body);
    }

    boolean isDialogShowing(Dialog owner) {
        return dialog == owner && !isFinishing() && !isDestroyed();
    }

    void applyServer(ServerProfile profile) {
        if (prefs.selectServer(profile)) home.clearSecret();
        home.restore();
        home.error("");
        dismiss();
    }

    void applyCustomServer(String host, int port) {
        if (prefs.server(host, port)) home.clearSecret();
        home.restore();
        home.error("");
        dismiss();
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
        LinearLayout menu = ui.row();
        int gap = ui.dp(6);
        menu.setPadding(gap, gap, gap, gap);
        addMenuItem(menu, R.drawable.ic_screen, "画面设置", this::picture);
        addMenuItem(menu, R.drawable.ic_network, "网络状态", this::network);
        boolean showPrivacy = session != null && session.supportsPrivacyScreen();
        if (showPrivacy) {
            LinearLayout privacyItem = addMenuItem(menu, R.drawable.ic_eye, "隐私屏", () -> {
                if (session != null) session.togglePrivacyScreen();
                dismiss();
            });
            ImageView icon = (ImageView) privacyItem.getChildAt(0);
            TextView label = (TextView) privacyItem.getChildAt(1);
            Runnable syncPrivacyItem = () -> {
                boolean on = session != null && session.privacyScreenEnabled();
                icon.setImageResource(on ? R.drawable.ic_hidden : R.drawable.ic_eye);
                icon.setColorFilter(on ? 0xff0284c7 : LIGHT_INK);
                label.setTextColor(on ? 0xff0284c7 : LIGHT_INK);
                label.setTypeface(Typeface.create(
                        "sans-serif", on ? Typeface.BOLD : Typeface.NORMAL));
                ui.lightTap(privacyItem, "隐私屏", on ? 0x180284c7 : 0, 14, () -> {
                    if (session != null) session.togglePrivacyScreen();
                    dismiss();
                });
            };
            refreshPanel = syncPrivacyItem;
            syncPrivacyItem.run();
        }
        addMenuItem(menu, R.drawable.ic_exit, "断开连接", this::confirmEnd);
        d.setContentView(menu);
        menuAnchor.position(d.getWindow(), ui.dp(showPrivacy ? 348 : 276), ui.dp(84));
        d.show();
    }

    private LinearLayout addMenuItem(LinearLayout menu, int glyph, String label, Runnable action) {
        LinearLayout item = ui.column();
        item.setGravity(Gravity.CENTER);
        ui.add(item, ui.mark(glyph, LIGHT_INK, 0), 23, 23, 0);
        ui.add(item, ui.text(label, 14, LIGHT_INK, false, false), WRAP_CONTENT, WRAP_CONTENT, 7);
        ui.lightTap(item, label, 0, 14, action);
        ui.grow(menu, item, MATCH_PARENT);
        return item;
    }

    private void network() {
        NetworkPanel network = new NetworkPanel(ui, panel("网络状态", 296),
                prefs.routeMode(), prefs.hud(), this::switchRouteMode, session::showHud);
        refreshPanel = () -> session.report(network);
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
            getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
                    | WindowManager.LayoutParams.FLAG_SECURE);
            home.showConnection();
            setContentView(home);
            setSessionBars(false);
            if (resumed) home.startVideo();
        }
    }

    private void showTools() {
        LinearLayout body = panel("远控工具");
        TextView stats = ui.text("", 14, LIGHT_NOTE, false, false);
        stats.setLineSpacing(ui.dp(4), 1);
        ui.add(body, stats, MATCH_PARENT, WRAP_CONTENT, 4);
        ui.add(body, ui.lightAction(R.drawable.ic_escape, "发送 Esc", () -> {
            session.escape();
            dismiss();
        }), MATCH_PARENT, 54, 12);
        View text = ui.lightLine(R.drawable.ic_type, "发送文字", this::sendText);
        ui.add(body, text, MATCH_PARENT, 54, 0);
        View privacy = ui.lightAction(R.drawable.ic_eye, "开启隐私屏", () -> {
            if (session != null) session.togglePrivacyScreen();
            dismiss();
        });
        ui.add(body, privacy, MATCH_PARENT, 54, 0);
        ui.add(body, ui.lightLine(R.drawable.ic_screen, "画质与帧率", this::picture), MATCH_PARENT, 54, 0);
        ui.add(body, ui.lightLine(R.drawable.ic_exit, "断开连接", this::confirmEnd), MATCH_PARENT, 54, 0);
        refreshPanel = () -> {
            stats.setText(session.summary());
            text.setVisibility(session.supportsText() ? View.VISIBLE : View.GONE);
            boolean supported = session.supportsPrivacyScreen();
            privacy.setVisibility(supported ? View.VISIBLE : View.GONE);
            if (supported) {
                boolean on = session.privacyScreenEnabled();
                LinearLayout row = (LinearLayout) privacy;
                ((ImageView) row.getChildAt(0)).setImageResource(on ? R.drawable.ic_hidden : R.drawable.ic_eye);
                ((TextView) row.getChildAt(2)).setText(on ? "关闭隐私屏" : "开启隐私屏");
            }
        };
        sessionInfoChanged();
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

    void applyPicture(int quality, int fps) {
        applyPicture(quality, fps, prefs.videoPreference());
    }

    void applyPicture(int quality, int fps, int preference) {
        prefs.picture(quality, fps, preference);
        if (session != null) session.video(quality, fps, preference);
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
