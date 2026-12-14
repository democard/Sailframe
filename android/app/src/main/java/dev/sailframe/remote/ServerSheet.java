package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.app.Dialog;
import android.os.SystemClock;
import android.text.InputType;
import android.util.Patterns;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.Space;
import android.widget.TextView;
import java.io.IOException;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Built-in / custom server picker dialog and bounded TCP latency probes. */
final class ServerSheet {
    private static final ExecutorService PROBES = Executors.newFixedThreadPool(4, r -> {
        Thread t = new Thread(r, "sailframe-server-probe");
        t.setDaemon(true);
        return t;
    });

    private ServerSheet() {}

    static void showPicker(MainActivity app, Dialog owner, LinearLayout body) {
        final Ui ui = app.ui;
        final ConnectionSettings prefs = app.prefs;
        for (ServerProfile profile : prefs.profiles()) {
            boolean selected = profile.id.equals(prefs.profile().id);
            LinearLayout card = ui.column();
            int padX = ui.dp(14), padY = ui.dp(10);
            card.setPadding(padX, padY, padX, padY);
            card.setBackground(ui.tile(selected ? 0x24fff4e0 : 0x44081522, 14,
                    selected ? 0x78f5c982 : 0x26e6eff7));
            card.setOnClickListener(v -> app.applyServer(profile));
            card.setFocusable(true);
            card.setContentDescription(profile.name + " " + profile.address());

            LinearLayout top = ui.row();
            ui.add(top, ui.mark(R.drawable.ic_server, selected ? INK : NOTE, 0), 18, 18, 0);
            ui.add(top, new Space(app), 8, 1, 0);
            TextView title = ui.text(profile.name + (selected ? " · 已选择" : ""), 15, INK, true);
            ui.grow(top, title, WRAP_CONTENT);
            TextView rttBadge = ui.text("测速中…", 12, NOTE, true);
            ui.add(top, rttBadge, WRAP_CONTENT, WRAP_CONTENT, 8);
            ui.add(card, top, MATCH_PARENT, WRAP_CONTENT, 0);

            TextView meta = ui.text(profile.address(), 13, NOTE, false);
            ui.add(card, meta, MATCH_PARENT, WRAP_CONTENT, 4);
            ui.add(body, card, MATCH_PARENT, WRAP_CONTENT, 8);

            PROBES.execute(() -> {
                int rtt = probeTcpRtt(profile.host, profile.port);
                app.runOnUiThread(() -> {
                    if (!app.isDialogShowing(owner)) return;
                    if (rtt >= 0) {
                        rttBadge.setText(rtt + " ms");
                        rttBadge.setTextColor(rtt < 40 ? SKY : (rtt < 100 ? SUN_GOLD : RED));
                    } else {
                        rttBadge.setText("超时");
                        rttBadge.setTextColor(RED);
                    }
                });
            });
        }
        ui.add(body, ui.line(R.drawable.ic_tune, "添加 / 修改自定义服务器", app::customServer),
                MATCH_PARENT, 54, 12);
    }

    static void showCustom(MainActivity app, LinearLayout body) {
        final Ui ui = app.ui;
        final ConnectionSettings prefs = app.prefs;
        TextView hint = ui.text("使用系统证书信任的信令服务器；电脑端也需配置相同地址。\n", 14, NOTE, false);
        hint.setLineSpacing(ui.dp(4), 1);
        ui.add(body, hint, MATCH_PARENT, WRAP_CONTENT, 2);

        EditText address = ui.edit("域名或 IPv4 地址",
                InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI, 253, 16);
        if (prefs.profile().id.equals("custom")) address.setText(prefs.host());
        EditText number = ui.edit("端口", InputType.TYPE_CLASS_NUMBER, 5, 16);
        number.setText(prefs.profile().id.equals("custom") ? String.valueOf(prefs.port()) : "9090");

        ui.add(body, ui.text("服务器地址", 14, INK, true), MATCH_PARENT, WRAP_CONTENT, 22);
        ui.add(body, ui.field(address, 0, null), MATCH_PARENT, 50, 8);
        ui.add(body, ui.text("端口", 14, INK, true), MATCH_PARENT, WRAP_CONTENT, 16);
        ui.add(body, ui.field(number, 0, null), MATCH_PARENT, 50, 8);
        ui.add(body, ui.button("保存", false, () -> {
            String host = address.getText().toString().trim();
            int port;
            try { port = Integer.parseInt(number.getText().toString()); }
            catch (NumberFormatException invalid) { port = 0; }
            if (!validHost(host)) {
                address.setError("请输入域名或 IPv4 地址，不含协议和端口");
                return;
            }
            if (port < 1 || port > 65535) {
                number.setError("端口范围：1 至 65535");
                return;
            }
            app.applyCustomServer(host, port);
        }), MATCH_PARENT, 52, 24);
    }

    private static int probeTcpRtt(String host, int port) {
        long started = SystemClock.elapsedRealtime();
        try (Socket socket = new Socket()) {
            socket.connect(new InetSocketAddress(host, port), 1500);
            return Math.max(1, (int) (SystemClock.elapsedRealtime() - started));
        } catch (IOException ignored) {
            return -1;
        }
    }

    private static boolean validHost(String host) {
        if (host.matches("[\\d.]+")) return Patterns.IP_ADDRESS.matcher(host).matches();
        for (String label : host.split("\\.", -1)) {
            if (!label.matches("(?i)[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?")) return false;
        }
        return true;
    }
}
