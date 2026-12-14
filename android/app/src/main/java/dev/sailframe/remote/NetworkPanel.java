package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.graphics.Typeface;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;
import java.util.Locale;
import java.util.function.Consumer;
import java.util.function.IntConsumer;

/** Live measurements supplied by the current peer and video surface. */
final class NetworkPanel {
    private final TextView route, delay, resolution, decoded, presented, refresh, decoder;
    private final TextView receiveRate, receivePackets, receiveLoss;

    NetworkPanel(Ui ui, LinearLayout body, int routeMode, boolean hudEnabled,
                 IntConsumer onRouteModeChange, Consumer<Boolean> onHudToggle) {
        route = row(ui, body, "连接方式");
        delay = row(ui, body, "往返延迟");
        resolution = row(ui, body, "画面分辨率");
        decoded = row(ui, body, "解码帧率");
        presented = row(ui, body, "送屏帧率");
        refresh = row(ui, body, "屏幕刷新率");
        receiveRate = row(ui, body, "视频接收码率");
        receivePackets = row(ui, body, "视频累计接收包数");
        receiveLoss = row(ui, body, "视频丢包率");
        decoder = row(ui, body, "解码器");

        View divider = new View(ui.context);
        divider.setBackgroundColor(LIGHT_LINE);
        ui.add(body, divider, MATCH_PARENT, 1, 8);

        LinearLayout modeRow = ui.row();
        modeRow.setMinimumHeight(ui.dp(40));
        ui.grow(modeRow, ui.text("连接模式", 15, LIGHT_INK, true, false), WRAP_CONTENT);
        LinearLayout segment = ui.row();
        segment.setBackground(ui.tile(LIGHT_WASH, 10, LIGHT_LINE));
        int pad = ui.dp(2);
        segment.setPadding(pad, pad, pad, pad);
        TextView autoBtn = ui.text("自动", 13, LIGHT_NOTE, false, false);
        TextView directBtn = ui.text("直连", 13, LIGHT_NOTE, false, false);
        TextView relayBtn = ui.text("中继", 13, LIGHT_NOTE, false, false);
        for (TextView btn : new TextView[] {autoBtn, directBtn, relayBtn}) {
            btn.setGravity(Gravity.CENTER);
            btn.setPadding(ui.dp(10), 0, ui.dp(10), 0);
        }
        ui.add(segment, autoBtn, WRAP_CONTENT, MATCH_PARENT, 0);
        ui.add(segment, directBtn, WRAP_CONTENT, MATCH_PARENT, 2);
        ui.add(segment, relayBtn, WRAP_CONTENT, MATCH_PARENT, 2);
        ui.add(modeRow, segment, WRAP_CONTENT, 32, 8);
        ui.add(body, modeRow, MATCH_PARENT, WRAP_CONTENT, 6);

        final int[] currentMode = {RouteMode.normalize(routeMode)};
        Runnable[] syncSegment = new Runnable[1];
        syncSegment[0] = () -> {
            int mode = currentMode[0];
            TextView[] btns = {autoBtn, directBtn, relayBtn};
            int[] modes = {RouteMode.AUTO, RouteMode.DIRECT, RouteMode.RELAY};
            String[] labels = {"自动", "直连", "中继"};
            for (int i = 0; i < 3; ++i) {
                boolean active = mode == modes[i];
                final int target = modes[i];
                btns[i].setTextColor(active ? LIGHT_BG : LIGHT_NOTE);
                btns[i].setTypeface(Typeface.create("sans-serif", active ? Typeface.BOLD : Typeface.NORMAL));
                ui.lightTap(btns[i], labels[i], active ? LIGHT_INK : 0, 8, () -> {
                    currentMode[0] = target;
                    syncSegment[0].run();
                    onRouteModeChange.accept(target);
                });
            }
        };
        syncSegment[0].run();

        LinearLayout toggleRow = ui.row();
        toggleRow.setMinimumHeight(ui.dp(40));
        ui.grow(toggleRow, ui.text("网络悬浮窗", 15, LIGHT_INK, true, false), WRAP_CONTENT);
        Switch sw = new Switch(ui.context);
        sw.setChecked(hudEnabled);
        sw.setOnCheckedChangeListener((ignored, checked) -> onHudToggle.accept(checked));
        ui.add(toggleRow, sw, WRAP_CONTENT, WRAP_CONTENT, 8);
        ui.add(body, toggleRow, MATCH_PARENT, WRAP_CONTENT, 4);
    }

    private static TextView row(Ui ui, LinearLayout body, String name) {
        LinearLayout line = ui.row();
        ui.add(line, ui.text(name, 15, LIGHT_NOTE, false, false), WRAP_CONTENT, WRAP_CONTENT, 0);
        TextView value = ui.text("—", 16, LIGHT_INK, true, false);
        value.setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
        value.setPadding(ui.dp(12), 0, 0, 0);
        ui.grow(line, value, WRAP_CONTENT);
        line.setMinimumHeight(ui.dp(36));
        ui.add(body, line, MATCH_PARENT, WRAP_CONTENT, 0);
        return value;
    }

    void update(String path, int rtt, int width, int height, int fps, int output, String codec,
                long inboundBps, long inboundPackets, float inboundLoss) {
        var screen = refresh.getDisplay();
        var mode = screen == null ? null : screen.getMode();
        int hz = mode != null ? Math.round(mode.getRefreshRate())
                : (screen == null ? 0 : Math.round(screen.getRefreshRate()));
        show(route, path);
        show(delay, rtt < 0 ? "" : rtt + " ms");
        show(resolution, width > 0 ? width + " × " + height : "");
        show(decoded, fps < 0 ? "" : fps + " FPS");
        show(presented, output + " FPS");
        show(refresh, hz > 0 ? hz + " Hz" : "");
        show(receiveRate, formatBitrate(inboundBps));
        show(receivePackets, inboundPackets < 0 ? "" : inboundPackets + " 包");
        show(receiveLoss, Float.isFinite(inboundLoss) && inboundLoss >= 0
                ? String.format(Locale.ROOT, "%.1f%%", inboundLoss * 100f) : "");
        show(decoder, codec);
    }

    private static String formatBitrate(long bitsPerSecond) {
        if (bitsPerSecond < 0) return "";
        if (bitsPerSecond < 1_000) return bitsPerSecond + " bps";
        if (bitsPerSecond < 1_000_000)
            return String.format(Locale.ROOT, "%.1f kbps", bitsPerSecond / 1_000.0);
        return String.format(Locale.ROOT, "%.2f Mbps", bitsPerSecond / 1_000_000.0);
    }

    private static void show(TextView field, String value) {
        String label = value.isEmpty() ? "—" : value;
        if (!label.contentEquals(field.getText())) field.setText(label);
    }
}
