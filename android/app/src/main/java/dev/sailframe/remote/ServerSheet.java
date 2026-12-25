package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.app.Dialog;
import android.os.SystemClock;
import android.text.InputType;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.Space;
import android.widget.TextView;
import dev.sailframe.remote.engine.SignalTrust;
import java.io.IOException;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Unified server picker dialog, private CA editor, and bounded TCP latency probes. */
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
        ServerProfile active = prefs.profile();
        List<ServerProfile> list = prefs.profiles();

        if (list.isEmpty()) {
            TextView empty = ui.text("尚未配置信令服务器，请先添加或导入服务器配置。", 14, NOTE, false);
            empty.setLineSpacing(ui.dp(4), 1);
            ui.add(body, empty, MATCH_PARENT, WRAP_CONTENT, 12);
        }

        for (ServerProfile profile : list) {
            boolean selected = active != null && profile.id.equals(active.id);
            LinearLayout card = ui.column();
            int padX = ui.dp(14), padY = ui.dp(10);
            card.setPadding(padX, padY, padX, padY);
            card.setBackground(ui.tile(selected ? 0x29c38d94 : 0x581a1a3e, 16,
                    selected ? 0x88d4a574 : 0x38c38d94));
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
            if (!profile.builtin) {
                ImageView edit = ui.icon(R.drawable.ic_tune, "编辑 " + profile.name, NOTE, 0,
                        () -> app.customServer(profile));
                ui.add(top, edit, 34, 34, 6);
            }
            ui.add(card, top, MATCH_PARENT, WRAP_CONTENT, 0);

            TextView meta = ui.text(profile.address() + " · " + profile.trustLabel(), 13, NOTE, false);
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

        ui.add(body, ui.line(R.drawable.ic_server, "添加服务器", () -> app.customServer(null)),
                MATCH_PARENT, 50, 12);
        ui.add(body, ui.line(R.drawable.ic_file, "导入配置（JSON 文件）", app::pickImportServersFile),
                MATCH_PARENT, 50, 0);
        ui.add(body, ui.line(R.drawable.ic_type, "从剪贴板导入配置", app::importServersFromClipboard),
                MATCH_PARENT, 50, 0);
        if (!prefs.customProfiles().isEmpty()) {
            ui.add(body, ui.line(R.drawable.ic_recent, "复制服务器配置（JSON）", app::exportServersToClipboard),
                    MATCH_PARENT, 50, 0);
        }
    }

    static void showCustom(MainActivity app, LinearLayout body, ServerProfile editing) {
        final Ui ui = app.ui;
        TextView hint = ui.text("与电脑端 servers.json 保持一致；私有 CA 指纹留空则使用系统证书校验。",
                14, NOTE, false);
        hint.setLineSpacing(ui.dp(4), 1);
        ui.add(body, hint, MATCH_PARENT, WRAP_CONTENT, 2);

        EditText nameInput = ui.edit("名称（可选）",
                InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS, 48, 16);
        EditText address = ui.edit("域名或 IPv4 地址",
                InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI, 253, 16);
        EditText number = ui.edit("端口", InputType.TYPE_CLASS_NUMBER, 5, 16);
        EditText pinInput = ui.edit("留空使用系统证书",
                InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS, 64, 14);

        if (editing != null) {
            nameInput.setText(editing.name);
            address.setText(editing.host);
            number.setText(String.valueOf(editing.port));
            pinInput.setText(editing.caPin);
        } else {
            number.setText("9090");
        }

        ui.add(body, ui.text("名称", 14, INK, true), MATCH_PARENT, WRAP_CONTENT, 16);
        ui.add(body, ui.field(nameInput, 0, null), MATCH_PARENT, 48, 6);
        ui.add(body, ui.text("服务器地址", 14, INK, true), MATCH_PARENT, WRAP_CONTENT, 12);
        ui.add(body, ui.field(address, 0, null), MATCH_PARENT, 48, 6);
        ui.add(body, ui.text("端口", 14, INK, true), MATCH_PARENT, WRAP_CONTENT, 12);
        ui.add(body, ui.field(number, 0, null), MATCH_PARENT, 48, 6);
        ui.add(body, ui.text("私有 CA 指纹（Base64 SHA-256，可选）", 14, INK, true), MATCH_PARENT, WRAP_CONTENT, 12);
        ui.add(body, ui.field(pinInput, 0, null), MATCH_PARENT, 48, 6);

        List<SignalTrust.InstalledCa> userCas = SignalTrust.listUserCas();
        if (!userCas.isEmpty()) {
            ui.add(body, ui.text("从已安装的用户 CA 填入", 13, NOTE, true), MATCH_PARENT, WRAP_CONTENT, 12);
            for (SignalTrust.InstalledCa ca : userCas) {
                LinearLayout row = ui.column();
                int px = ui.dp(12), py = ui.dp(8);
                row.setPadding(px, py, px, py);
                row.setBackground(ui.tile(0x441a1a3e, 12, 0x38c38d94));
                row.setFocusable(true);
                row.setOnClickListener(v -> {
                    pinInput.setText(ca.pin);
                    pinInput.setError(null);
                    app.note("已填入 CA 指纹：" + ca.label);
                });
                ui.add(row, ui.text(ca.label, 14, INK, true), MATCH_PARENT, WRAP_CONTENT, 0);
                String shortPin = ca.pin.length() > 20
                        ? ca.pin.substring(0, 12) + "…" + ca.pin.substring(ca.pin.length() - 6)
                        : ca.pin;
                ui.add(row, ui.text(shortPin, 12, NOTE, false), MATCH_PARENT, WRAP_CONTENT, 2);
                ui.add(body, row, MATCH_PARENT, WRAP_CONTENT, 6);
            }
        }

        ui.add(body, ui.button("保存", false, () -> {
            String name = nameInput.getText().toString().trim();
            String host = address.getText().toString().trim();
            int port;
            try { port = Integer.parseInt(number.getText().toString().trim()); }
            catch (NumberFormatException invalid) { port = 0; }
            String pin = pinInput.getText().toString().trim();
            if (!ServerConfigJson.isValidHost(host)) {
                address.setError("请输入域名或 IPv4 地址，不含协议和端口");
                return;
            }
            if (port < 1 || port > 65535) {
                number.setError("端口范围：1 至 65535");
                return;
            }
            if (!pin.isEmpty() && !ServerProfile.isValidCaPin(pin)) {
                pinInput.setError("请输入有效的 44 位 Base64 SHA-256 指纹，或留空");
                return;
            }
            app.saveCustomServer(editing == null ? null : editing.id, name, host, port, pin);
        }), MATCH_PARENT, 52, 20);

        if (editing != null && !editing.builtin) {
            ui.add(body, ui.line(R.drawable.ic_close, "删除此服务器",
                    () -> app.deleteCustomServer(editing.id)), MATCH_PARENT, 48, 8);
        }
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
}