package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import dev.sailframe.remote.engine.FileTransfer;
import java.util.List;
import java.util.Locale;
import java.util.function.IntConsumer;

/** Light floating panel for bidirectional file transfer inside an active session. */
final class FileTransferPanel {
    private final Ui ui;
    private final LinearLayout list;
    private final TextView empty;
    private final IntConsumer cancel;
    private final java.util.function.Consumer<FileTransfer.TransferItem> open;

    FileTransferPanel(Ui ui, LinearLayout body, Runnable sendFiles,
                      IntConsumer cancel,
                      java.util.function.Consumer<FileTransfer.TransferItem> open) {
        this.ui = ui;
        this.cancel = cancel;
        this.open = open;
        ui.add(body, ui.lightButton("发送文件到电脑", sendFiles), MATCH_PARENT, 48, 12);
        list = ui.column();
        ui.add(body, list, MATCH_PARENT, WRAP_CONTENT, 10);
        empty = ui.text("接收的文件将保存至 下载/Sailframe", 13, LIGHT_NOTE, false, false);
        empty.setGravity(Gravity.CENTER_HORIZONTAL);
        ui.add(body, empty, MATCH_PARENT, WRAP_CONTENT, 12);
    }

    void update(List<FileTransfer.TransferItem> items) {
        list.removeAllViews();
        if (items == null || items.isEmpty()) {
            empty.setVisibility(View.VISIBLE);
            return;
        }
        empty.setVisibility(View.GONE);
        // Show newest transfers first.
        for (int i = items.size() - 1; i >= 0; i--) {
            FileTransfer.TransferItem item = items.get(i);
            list.addView(buildRow(item), MATCH_PARENT, WRAP_CONTENT);
            LinearLayout.LayoutParams lp = (LinearLayout.LayoutParams) list.getChildAt(list.getChildCount() - 1).getLayoutParams();
            lp.topMargin = ui.dp(i == items.size() - 1 ? 4 : 8);
        }
    }

    private View buildRow(FileTransfer.TransferItem item) {
        LinearLayout card = ui.column();
        card.setBackground(ui.tile(LIGHT_WASH, 12, LIGHT_LINE));
        int pad = ui.dp(11);
        card.setPadding(pad, pad, pad, pad);

        LinearLayout top = ui.row();
        String arrow = item.outgoing ? "↑ " : "↓ ";
        TextView name = ui.text(arrow + item.name, 14, LIGHT_INK, true, false);
        name.setSingleLine(true);
        name.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
        ui.grow(top, name, WRAP_CONTENT);

        if (item.state == FileTransfer.State.PENDING || item.state == FileTransfer.State.ACTIVE) {
            TextView act = ui.text("取消", 13, 0xffb91c1c, true, false);
            act.setPadding(ui.dp(8), ui.dp(4), ui.dp(4), ui.dp(4));
            ui.lightTap(act, "取消传输", 0, 8, () -> cancel.accept(item.id));
            ui.add(top, act, WRAP_CONTENT, WRAP_CONTENT, 6);
        } else if (item.state == FileTransfer.State.DONE && !item.outgoing && item.savedUri != null) {
            TextView act = ui.text("打开", 13, 0xff0284c7, true, false);
            act.setPadding(ui.dp(8), ui.dp(4), ui.dp(4), ui.dp(4));
            ui.lightTap(act, "打开文件", 0, 8, () -> open.accept(item));
            ui.add(top, act, WRAP_CONTENT, WRAP_CONTENT, 6);
        }
        ui.add(card, top, MATCH_PARENT, WRAP_CONTENT, 0);

        String status = switch (item.state) {
            case PENDING -> "等待对方确认…";
            case ACTIVE -> formatBytes(item.transferred) + " / " + formatBytes(item.size);
            case DONE -> (item.outgoing ? "已发送 · " : "已保存 · ") + formatBytes(item.size);
            case FAILED -> "失败" + (item.error.isEmpty() ? "" : " · " + item.error);
            case CANCELLED -> "已取消";
        };
        ui.add(card, ui.text(status, 12, LIGHT_NOTE, false, false), MATCH_PARENT, WRAP_CONTENT, 4);

        if (item.state == FileTransfer.State.ACTIVE && item.size > 0) {
            ProgressBar bar = new ProgressBar(ui.context, null, android.R.attr.progressBarStyleHorizontal);
            bar.setMax(100);
            bar.setProgress((int) Math.min(100, item.transferred * 100L / item.size));
            bar.setProgressTintList(android.content.res.ColorStateList.valueOf(0xff0284c7));
            ui.add(card, bar, MATCH_PARENT, 6, 6);
        }
        return card;
    }

    private static String formatBytes(long bytes) {
        if (bytes < 1024) return bytes + " B";
        if (bytes < 1024 * 1024) return String.format(Locale.US, "%.1f KB", bytes / 1024.0);
        if (bytes < 1024L * 1024 * 1024) return String.format(Locale.US, "%.2f MB", bytes / (1024.0 * 1024.0));
        return String.format(Locale.US, "%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
    }
}
