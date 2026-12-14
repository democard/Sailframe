package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.graphics.drawable.GradientDrawable;
import android.view.*;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.Locale;
import java.util.StringJoiner;

/** Compact, draggable in-session network pill displaying path, FPS, latency, and bitrate. */
final class SessionHud extends LinearLayout {
    private final Ui ui;
    private final View dot;
    private final TextView label;
    private final int slop;
    private float startX, startY, originX, originY;
    private boolean dragging, placed;

    SessionHud(Ui ui) {
        super(ui.context);
        this.ui = ui;
        this.slop = ViewConfiguration.get(ui.context).getScaledTouchSlop();
        setGravity(Gravity.CENTER_VERTICAL);
        setBackground(ui.tile(0xd40c1b29, 18, 0x40e6eff7));
        setPadding(ui.dp(10), ui.dp(5), ui.dp(10), ui.dp(5));
        setElevation(ui.dp(2));
        setPointerIcon(PointerIcon.getSystemIcon(ui.context, PointerIcon.TYPE_ARROW));
        setVisibility(GONE);

        GradientDrawable dotBg = new GradientDrawable();
        dotBg.setShape(GradientDrawable.OVAL);
        dotBg.setColor(0x99ffffff);
        dot = new View(ui.context);
        dot.setBackground(dotBg);
        ui.add(this, dot, 8, 8, 0);

        label = ui.text("", 12, LIGHT_BG, true, false);
        ui.add(this, label, WRAP_CONTENT, WRAP_CONTENT, 6);
    }

    void update(String route, int presentedFps, int latencyMs, long inboundVideoBps) {
        GradientDrawable dotBg = (GradientDrawable) dot.getBackground();
        if ("局域网".equals(route) || "直连".equals(route)) dotBg.setColor(SKY);
        else if ("P2P".equals(route)) dotBg.setColor(AZURE);
        else if ("中继".equals(route)) dotBg.setColor(TERRACOTTA);
        else dotBg.setColor(0x99ffffff);

        StringJoiner parts = new StringJoiner(" · ");
        parts.add(route == null || route.isEmpty() ? "连接中" : route);
        parts.add(presentedFps + " FPS");
        if (latencyMs >= 0) parts.add(latencyMs + " ms");
        if (inboundVideoBps > 0) {
            parts.add(inboundVideoBps >= 1_000_000
                    ? String.format(Locale.ROOT, "%.1f Mbps", inboundVideoBps / 1_000_000.0)
                    : String.format(Locale.ROOT, "%.0f kbps", inboundVideoBps / 1_000.0));
        }
        String text = parts.toString();
        if (!text.contentEquals(label.getText())) label.setText(text);
    }

    void clampToParent(int parentW, int parentH) {
        if (!placed || getWidth() <= 0 || getHeight() <= 0) return;
        move(getX(), getY(), parentW, parentH);
    }

    private void switchToFreeOrigin() {
        if (placed) return;
        float currentX = getX(), currentY = getY();
        FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) getLayoutParams();
        lp.gravity = Gravity.TOP | Gravity.LEFT;
        lp.leftMargin = 0;
        lp.topMargin = 0;
        setLayoutParams(lp);
        // Set translation directly after stripping CENTER_HORIZONTAL so later
        // text-width updates never shift getLeft() underneath a dragged pill.
        setX(currentX);
        setY(currentY);
        placed = true;
    }

    private void move(float x, float y, int parentW, int parentH) {
        int inset = ui.dp(10);
        float maxX = Math.max(inset, parentW - getWidth() - inset);
        float maxY = Math.max(inset, parentH - getHeight() - inset);
        setX(Math.max(inset, Math.min(maxX, x)));
        setY(Math.max(inset, Math.min(maxY, y)));
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN -> {
                if (e.getButtonState() != 0 && !e.isButtonPressed(MotionEvent.BUTTON_PRIMARY)) return true;
                startX = e.getRawX();
                startY = e.getRawY();
                originX = getX();
                originY = getY();
                dragging = false;
                return true;
            }
            case MotionEvent.ACTION_MOVE -> {
                float dx = e.getRawX() - startX, dy = e.getRawY() - startY;
                if (!dragging && Math.hypot(dx, dy) > slop) dragging = true;
                if (dragging) {
                    switchToFreeOrigin();
                    View parent = (View) getParent();
                    if (parent != null) move(originX + dx, originY + dy, parent.getWidth(), parent.getHeight());
                }
                return true;
            }
            case MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                dragging = false;
                return true;
            }
        }
        return super.onTouchEvent(e);
    }
}
