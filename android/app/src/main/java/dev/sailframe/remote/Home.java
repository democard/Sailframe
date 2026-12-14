package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.graphics.*;
import android.os.Build;
import android.text.*;
import android.text.method.PasswordTransformationMethod;
import android.view.*;
import android.view.inputmethod.*;
import android.widget.*;
import dev.sailframe.remote.engine.Login;

/** Full-bleed Harbor Glass entry ("淡边玻璃"): saved computers open directly without password exposure. */
final class Home extends FrameLayout {
    private final MainActivity app;
    private final Ui ui;
    private final ConnectionSettings prefs;
    private final EditText deviceId, password;
    private final ImageView eye;
    private final Harbor harbor;
    private final TextView alert, endpoint, recent, routeAuto, routeDirect, routeRelay;
    private final LinearLayout recentBar, server, routeRow;
    private final FrameLayout center;
    private LinearLayout.LayoutParams deviceSpacing, connectSpacing;
    private final LinearLayout brand, card;
    private final ScrollView scroll;
    private final LinearLayout form, fields, connect;
    private final SavedComputer savedComputer;
    private final CheckBox remember;
    private int top, left, right, bottom;
    private boolean visiblePassword, rememberNew = true;
    private Integer renderedRouteMode;

    private void reveal() {
        View focused = findFocus();
        if (focused instanceof EditText)
            focused.requestRectangleOnScreen(
                    new Rect(0, 0, focused.getWidth(), focused.getHeight() + ui.dp(12)), true);
    }

    Home(MainActivity app) {
        super(app);
        this.app = app;
        ui = app.ui;
        prefs = app.prefs;
        setBackgroundColor(0xff082c35);
        setFocusableInTouchMode(true);
        remember = new CheckBox(app);
        remember.setButtonTintList(android.content.res.ColorStateList.valueOf(GREEN));
        harbor = new Harbor(app);
        center = new FrameLayout(app);
        server = ui.row();
        routeRow = ui.row();
        routeAuto = ui.text("自动", 13, NOTE, false, false);
        routeDirect = ui.text("直连", 13, NOTE, false, false);
        routeRelay = ui.text("中继", 13, NOTE, false, false);
        brand = ui.row();
        scroll = new ScrollView(app);
        card = ui.column();
        form = ui.column();
        fields = ui.column();
        connect = ui.button("连接", true, this::submit);
        savedComputer = new SavedComputer(ui, this::submit, this::switchComputer);
        endpoint = ui.text("", 14, NOTE, false);
        recentBar = ui.row();
        recent = ui.text("", 13, GREEN, false);
        deviceId = ui.edit("输入 9 位设备 ID", InputType.TYPE_CLASS_NUMBER, 9, 17);
        password = ui.edit("输入电脑端密码",
                InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD, 256, 17);
        eye = ui.icon(R.drawable.ic_eye, "显示密码", NOTE, 0, () -> showPassword(!visiblePassword));
        alert = ui.text("", 14, RED, true);
        buildLayout();
        buildHeader();
        ui.add(form, savedComputer, MATCH_PARENT, WRAP_CONTENT, 22);
        ui.add(form, fields, MATCH_PARENT, WRAP_CONTENT, 0);
        buildDeviceInput();
        buildPasswordInput();
        buildActions();
        restore();
        watchInsets();
    }

    private void buildLayout() {
        addView(harbor, MATCH_PARENT, MATCH_PARENT);

        ui.add(brand, ui.mark(R.drawable.sail, 0, 0), 48, 48, 0);
        TextView word = ui.text("Sailframe", 26, WHITE, true);
        word.setLetterSpacing(-.035f);
        ui.add(brand, word, WRAP_CONTENT, WRAP_CONTENT, 4);
        addView(brand, ui.at(WRAP_CONTENT, WRAP_CONTENT, Gravity.TOP | Gravity.LEFT, 0, 0));

        card.setBackground(ui.glassTile(GLASS_TOP, GLASS_BOT, 28, GLASS_RIM));
        int pad = ui.dp(26);
        card.setPadding(pad, pad, pad, pad);
        card.addView(form, MATCH_PARENT, WRAP_CONTENT);

        scroll.setVerticalScrollBarEnabled(false);
        scroll.setFillViewport(true);
        scroll.setOverScrollMode(OVER_SCROLL_IF_CONTENT_SCROLLS);
        center.addView(card, ui.at(420, WRAP_CONTENT, Gravity.CENTER, 0, 0));
        scroll.addView(center, MATCH_PARENT, WRAP_CONTENT);
        addView(scroll, MATCH_PARENT, MATCH_PARENT);
    }

    private void buildHeader() {
        LinearLayout title = ui.row();
        ui.grow(title, ui.text("连接电脑", 30, INK, true), WRAP_CONTENT);
        ImageView gear = ui.icon(R.drawable.ic_tune, "连接设置", WHITE, 0x22eefff4, app::settings);
        gear.setBackground(new android.graphics.drawable.RippleDrawable(
                android.content.res.ColorStateList.valueOf(0x28ffffff),
                ui.tile(0x22eefff4, 12, 0x38effff3), ui.tile(0xffffffff, 12, 0)));
        ui.add(title, gear, 44, 44, 6);
        ui.add(form, title, MATCH_PARENT, WRAP_CONTENT, 0);

        ui.add(server, ui.mark(R.drawable.ic_server, NOTE, 0), 17, 17, 0);
        ui.grow(server, endpoint, WRAP_CONTENT);
        ((LinearLayout.LayoutParams) endpoint.getLayoutParams()).leftMargin = ui.dp(8);
        ui.add(server, ui.mark(R.drawable.ic_next, MUTED, 0), 14, 14, 6);
        var topLine = new android.graphics.drawable.GradientDrawable();
        topLine.setColor(LINE);
        var botLine = new android.graphics.drawable.GradientDrawable();
        botLine.setColor(LINE);
        var hair = new android.graphics.drawable.LayerDrawable(
                new android.graphics.drawable.Drawable[] {topLine, botLine});
        hair.setLayerHeight(0, ui.dp(1));
        hair.setLayerGravity(0, Gravity.TOP);
        hair.setLayerHeight(1, ui.dp(1));
        hair.setLayerGravity(1, Gravity.BOTTOM);
        ui.tapDrawable(server, "服务器设置", hair, 0, 0x20ffffff, app::server);
        server.setPadding(ui.dp(2), 0, ui.dp(2), 0);
        ui.add(form, server, MATCH_PARENT, 46, 14);

        ui.add(routeRow, ui.mark(R.drawable.ic_network, NOTE, 0), 17, 17, 0);
        TextView routeLabel = ui.text("连接方式", 14, NOTE, false);
        ui.grow(routeRow, routeLabel, WRAP_CONTENT);
        ((LinearLayout.LayoutParams) routeLabel.getLayoutParams()).leftMargin = ui.dp(8);

        LinearLayout segment = ui.row();
        segment.setBackground(ui.tile(WASH, 11, 0x3ce1fff1));
        int pad = ui.dp(3);
        segment.setPadding(pad, pad, pad, pad);
        routeAuto.setGravity(Gravity.CENTER);
        routeAuto.setPadding(ui.dp(12), 0, ui.dp(12), 0);
        routeDirect.setGravity(Gravity.CENTER);
        routeDirect.setPadding(ui.dp(12), 0, ui.dp(12), 0);
        routeRelay.setGravity(Gravity.CENTER);
        routeRelay.setPadding(ui.dp(12), 0, ui.dp(12), 0);
        ui.add(segment, routeAuto, WRAP_CONTENT, MATCH_PARENT, 0);
        ui.add(segment, routeDirect, WRAP_CONTENT, MATCH_PARENT, 2);
        ui.add(segment, routeRelay, WRAP_CONTENT, MATCH_PARENT, 2);
        ui.add(routeRow, segment, WRAP_CONTENT, 34, 8);
        routeRow.setPadding(ui.dp(2), 0, ui.dp(2), 0);
        ui.add(form, routeRow, MATCH_PARENT, 42, 8);
    }

    private void selectRoute(int mode) {
        int normalized = RouteMode.normalize(mode);
        if (prefs.routeMode() == normalized) return;
        prefs.routeMode(normalized);
        updateRouteMode();
    }

    private void updateRouteMode() {
        int mode = prefs.routeMode();
        if (renderedRouteMode != null && renderedRouteMode == mode) return;
        renderedRouteMode = mode;

        boolean auto = mode == RouteMode.AUTO;
        routeAuto.setTextColor(auto ? WHITE : NOTE);
        routeAuto.setTypeface(Typeface.create("sans-serif", auto ? Typeface.BOLD : Typeface.NORMAL));
        ui.tapDrawable(routeAuto, "自动优先直连",
                ui.tile(auto ? 0x2ee2eef4 : 0, 8, auto ? 0x78e2eef4 : 0), 8,
                auto ? 0x28ffffff : 0x20ffffff, () -> selectRoute(RouteMode.AUTO));

        boolean direct = mode == RouteMode.DIRECT;
        routeDirect.setTextColor(direct ? GREEN : NOTE);
        routeDirect.setTypeface(Typeface.create("sans-serif", direct ? Typeface.BOLD : Typeface.NORMAL));
        ui.tapDrawable(routeDirect, "仅直连",
                ui.tile(direct ? 0x305fd1a5 : 0, 8, direct ? 0x885fd1a5 : 0), 8,
                direct ? 0x28ffffff : 0x20ffffff, () -> selectRoute(RouteMode.DIRECT));

        boolean relay = mode == RouteMode.RELAY;
        routeRelay.setTextColor(relay ? AMBER : NOTE);
        routeRelay.setTypeface(Typeface.create("sans-serif", relay ? Typeface.BOLD : Typeface.NORMAL));
        ui.tapDrawable(routeRelay, "强制中继",
                ui.tile(relay ? 0x36f6d99a : 0, 8, relay ? 0x88f6d99a : 0), 8,
                relay ? 0x28ffffff : 0x20ffffff, () -> selectRoute(RouteMode.RELAY));
    }

    private void buildDeviceInput() {
        LinearLayout label = ui.row();
        ui.grow(label, ui.text("设备 ID", 15, INK, true), WRAP_CONTENT);
        ui.add(recentBar, ui.mark(R.drawable.ic_recent, INK, 0), 15, 15, 0);
        ui.add(recentBar, recent, WRAP_CONTENT, WRAP_CONTENT, 5);
        ui.tap(recentBar, "填入上次连接的设备 ID", 0, 9, this::fillRecent);
        ui.add(label, recentBar, WRAP_CONTENT, 36, 4);
        ui.add(fields, label, MATCH_PARENT, 36, 20);
        deviceSpacing = (LinearLayout.LayoutParams) label.getLayoutParams();
        deviceId.setImeOptions(EditorInfo.IME_ACTION_NEXT | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        InputFilter groupedDigits = (source, start, end, current, from, to) -> {
            String digits = source.subSequence(start, end).toString().replaceAll("[\\s-]", "");
            int newLength = current.length() - (to - from) + digits.length();
            if (newLength > 9 || !digits.matches("[0-9]*")) return current.subSequence(from, to);
            return digits;
        };
        deviceId.setFilters(new InputFilter[] {groupedDigits});
        deviceId.setLetterSpacing(.015f);
        deviceId.setOnEditorActionListener((v, action, e) -> {
            if (action != EditorInfo.IME_ACTION_NEXT) return false;
            Ui.showKeyboard(password);
            return true;
        });
        ui.add(fields, ui.field(deviceId, R.drawable.ic_monitor, null), MATCH_PARENT, 58, 4);
    }

    private void buildPasswordInput() {
        LinearLayout label = ui.row();
        ui.grow(label, ui.text("访问密码", 15, INK, true), WRAP_CONTENT);
        remember.setText("记住此电脑");
        remember.setTextSize(14);
        remember.setTextColor(NOTE);
        remember.setOnClickListener(v -> {
            rememberNew = remember.isChecked();
            if (!rememberNew) prefs.forgetAccess(device());
            updateRecent();
        });
        ui.add(label, remember, WRAP_CONTENT, 44, 0);
        ui.add(fields, label, MATCH_PARENT, 44, 9);
        showPassword(false);
        password.setOnEditorActionListener((v, action, e) -> {
            if (action == EditorInfo.IME_ACTION_DONE
                    || (e != null && e.getKeyCode() == KeyEvent.KEYCODE_ENTER)) {
                if (e == null || e.getAction() == KeyEvent.ACTION_DOWN) submit();
                return true;
            }
            return false;
        });
        ui.add(fields, ui.field(password, R.drawable.ic_lock, eye), MATCH_PARENT, 58, 1);
    }

    private void buildActions() {
        alert.setVisibility(GONE);
        alert.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        ui.add(form, alert, MATCH_PARENT, WRAP_CONTENT, 12);
        Ui.onEdit(deviceId, ignored -> {
            clearSecret();
            remember.setChecked(rememberNew || !prefs.access(device()).isEmpty());
            updateRecent();
            error("");
        });
        Ui.onEdit(password, ignored -> error(""));
        ui.add(form, connect, MATCH_PARENT, 57, 29);
        connectSpacing = (LinearLayout.LayoutParams) connect.getLayoutParams();
    }

    private void watchInsets() {
        if (Build.VERSION.SDK_INT >= 30)
            setOnApplyWindowInsetsListener((v, ins) -> {
                Insets i = ins.getInsets(WindowInsets.Type.systemBars()
                        | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
                left = i.left;
                top = i.top;
                right = i.right;
                bottom = i.bottom;
                requestLayout();
                if (ins.isVisible(WindowInsets.Type.ime())) post(this::reveal);
                return ins;
            });
    }

    private String device() {
        return deviceId.getText().toString();
    }

    private void fillRecent() {
        restore();
        if (savedComputer.getVisibility() == VISIBLE)
            app.getSystemService(InputMethodManager.class).hideSoftInputFromWindow(getWindowToken(), 0);
        else
            Ui.showKeyboard(password);
    }

    void restore() {
        rememberNew = true;
        deviceId.setText(prefs.recent());
        deviceId.setSelection(deviceId.length());
        showConnection();
    }

    void showConnection() {
        ServerProfile selected = prefs.profile();
        endpoint.setText(selected.name + "  ·  " + selected.address());
        updateRouteMode();
        updateRecent();
        showSaved(deviceId.length() == 9 && !prefs.access(device()).isEmpty());
    }

    private void showSaved(boolean saved) {
        if (saved) savedComputer.display(device());
        fields.setVisibility(saved ? GONE : VISIBLE);
        connect.setVisibility(saved ? GONE : VISIBLE);
        savedComputer.setVisibility(saved ? VISIBLE : GONE);
    }

    private void switchComputer() {
        showSaved(false);
        deviceId.setText("");
        Ui.showKeyboard(deviceId);
    }

    private void showPassword(boolean show) {
        visiblePassword = show;
        int index = password.getSelectionEnd();
        password.setTransformationMethod(show ? null : PasswordTransformationMethod.getInstance());
        if (index >= 0) password.setSelection(index);
        eye.setImageResource(show ? R.drawable.ic_hidden : R.drawable.ic_eye);
        eye.setContentDescription(show ? "隐藏密码" : "显示密码");
    }

    void clearSecret() {
        password.getText().clear();
        showPassword(false);
    }

    private void updateRecent() {
        String last = prefs.recent();
        boolean current = last.equals(device());
        boolean hasSaved = !prefs.access(last).isEmpty();
        recentBar.setVisibility(last.isEmpty() || (current && !hasSaved) ? GONE : VISIBLE);
        if (last.length() != 9) return;
        recentBar.setContentDescription(hasSaved ? "返回已保存的电脑" : "填入上次连接的设备 ID");
        recent.setText(current ? "返回已保存的电脑" : app.getString(R.string.last_device,
                last.substring(0, 3), last.substring(3, 6), last.substring(6)));
    }

    void error(String s) {
        alert.setText(s);
        alert.setVisibility(s.isEmpty() ? GONE : VISIBLE);
    }

    private void submit() {
        if (prefs.host().isEmpty()) {
            app.server();
            return;
        }
        if (deviceId.length() != 9) {
            error("设备 ID 应为 9 位数字");
            deviceId.requestFocus();
            return;
        }
        String saved = savedComputer.getVisibility() == VISIBLE ? prefs.access(device()) : "";
        if (password.length() == 0 && saved.isEmpty()) {
            showSaved(false);
            error("请输入电脑端的访问密码");
            Ui.showKeyboard(password);
            return;
        }
        Login login = password.length() == 0 ? Login.saved(saved)
                : Login.entered(password.getText().toString(), remember.isChecked());
        clearSecret();
        rememberNew = true;
        requestFocus();
        error("");
        app.start(device(), login);
    }

    void startVideo() {
        harbor.startVideo();
    }

    void stopVideo() {
        harbor.stopVideo();
    }

    @Override
    protected void onMeasure(int w, int h) {
        int width = MeasureSpec.getSize(w), height = MeasureSpec.getSize(h);
        boolean wide = width >= ui.dp(760) && width > height;
        boolean compact = height - bottom - top < ui.dp(480) && bottom > ui.dp(100);
        server.setVisibility(compact ? GONE : VISIBLE);
        routeRow.setVisibility(compact ? GONE : VISIBLE);
        brand.setVisibility(compact ? GONE : VISIBLE);

        int padY = ui.dp(compact ? 8 : (wide ? 28 : 72));
        int padRight = wide ? Math.max(right + ui.dp(28), Math.round(width * .06f)) : right + ui.dp(16);
        int padLeft = wide ? left + ui.dp(28) : left + ui.dp(16);
        center.setPadding(padLeft, top + padY, padRight, bottom + ui.dp(compact ? 8 : 24));

        deviceSpacing.topMargin = ui.dp(compact ? 4 : 18);
        connectSpacing.topMargin = ui.dp(compact ? 10 : 24);

        FrameLayout.LayoutParams bp = (FrameLayout.LayoutParams) brand.getLayoutParams();
        bp.leftMargin = left + ui.dp(wide ? 32 : 20);
        bp.topMargin = top + ui.dp(wide ? 22 : 14);

        int available = width - padLeft - padRight;
        int cardWidth = Math.max(1, Math.min(ui.dp(424), available));
        FrameLayout.LayoutParams cp = (FrameLayout.LayoutParams) card.getLayoutParams();
        cp.width = cardWidth;
        cp.gravity = wide ? (Gravity.END | Gravity.CENTER_VERTICAL) : Gravity.CENTER;
        super.onMeasure(w, h);
    }
}
