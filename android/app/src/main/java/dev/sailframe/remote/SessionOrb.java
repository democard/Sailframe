package dev.sailframe.remote;

import android.graphics.Rect;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.view.PointerIcon;
import android.view.ViewConfiguration;
import android.widget.ImageView;
import java.util.Collections;

/** A session-local control. Only its visible circle owns input. */
final class SessionOrb extends ImageView {
    private final Ui ui;
    private final int inset, slop;
    private final Runnable open;
    private float maxX, maxY, startX, startY, originX, originY;
    private float heightFraction = 1f;
    private String route = "";
    private boolean left = true, dragging, expanded;

    SessionOrb(Ui ui, Runnable open) {
        super(ui.context);
        this.ui = ui;
        this.inset = ui.dp(8);
        this.open = open;
        slop = ViewConfiguration.get(getContext()).getScaledTouchSlop();
        setImageResource(R.drawable.sail);
        setColorFilter(Ui.WHITE);
        setScaleType(ScaleType.FIT_CENTER);
        applyRing();
        setElevation(ui.dp(3));
        setContentDescription("远控菜单");
        setPointerIcon(PointerIcon.getSystemIcon(getContext(), PointerIcon.TYPE_ARROW));
        setFocusable(true);
        setClickable(true);
        updateAlpha();
    }

    private void updateGestureExclusion() {
        if (Build.VERSION.SDK_INT >= 29 && getWidth() > 0 && getHeight() > 0) {
            setSystemGestureExclusionRects(Collections.singletonList(
                    new Rect(0, 0, getWidth(), getHeight())));
        }
    }

    @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
        super.onLayout(changed, l, t, r, b);
        updateGestureExclusion();
    }

    void route(String path) {
        String normalized = path == null ? "" : path;
        if (normalized.equals(route)) return;
        route = normalized;
        applyRing();
        updateAlpha();
    }

    private void applyRing() {
        GradientDrawable ring = new GradientDrawable();
        ring.setShape(GradientDrawable.OVAL);
        ring.setColor(0xdc101e2b);
        if ("局域网".equals(route) || "直连".equals(route)) {
            ring.setStroke(ui.dp(3), Ui.SKY);
        } else if ("P2P".equals(route)) {
            ring.setStroke(ui.dp(3), Ui.AZURE);
        } else if ("中继".equals(route)) {
            ring.setStroke(ui.dp(3), Ui.TERRACOTTA);
        } else {
            ring.setStroke(ui.dp(1), 0x48e6eff7);
        }
        setBackground(ring);
    }

    void expanded(boolean open) {
        expanded = open;
        updateAlpha();
    }

    private void updateAlpha() {
        setAlpha(expanded || isPressed() ? 1f : .32f);
    }

    /** Expand away from the dock, keeping the panel's near corner fixed as content changes. */
    void position(Window window, int requestedWidth, int height) {
        View host = (View) getParent();
        int gap = inset;
        int width = Math.min(requestedWidth, host.getWidth() - 2 * gap);
        int edge = left ? Math.round(getX()) : host.getWidth() - Math.round(getX()) - getWidth();
        boolean bottom = getY() + getHeight() / 2f > host.getHeight() / 2f;
        WindowManager.LayoutParams p = window.getAttributes();
        p.gravity = (left ? Gravity.LEFT : Gravity.RIGHT) | (bottom ? Gravity.BOTTOM : Gravity.TOP);
        p.x = Math.min(edge + getWidth() + gap, host.getWidth() - width - gap);
        p.y = bottom ? host.getHeight() - Math.round(getY()) - getHeight() : Math.round(getY());
        p.width = width;
        p.height = height;
        window.setAttributes(p);
    }

    void place(int width, int height) {
        maxX = Math.max(0, width - getWidth());
        maxY = Math.max(0, height - getHeight());
        if (dragging) move(getX(), getY());
        else dock();
        updateGestureExclusion();
    }

    private void dock() {
        move(left ? 0 : maxX, heightFraction * maxY);
    }

    private void move(float x, float y) {
        setX(clamp(x, maxX));
        setY(clamp(y, maxY));
    }

    private float clamp(float value, float limit) {
        float gap = Math.min(inset, limit / 2);
        return Math.max(gap, Math.min(limit - gap, value));
    }

    private boolean inside(MotionEvent e) {
        float r = getWidth() / 2f;
        float dx = e.getX() - r, dy = e.getY() - r;
        return dx * dx + dy * dy <= r * r;
    }

    @Override public PointerIcon onResolvePointerIcon(MotionEvent e, int index) {
        return inside(e) ? getPointerIcon() : null;
    }

    @Override public boolean onGenericMotionEvent(MotionEvent e) {
        return inside(e);
    }

    @Override public boolean onHoverEvent(MotionEvent e) {
        boolean over = e.getActionMasked() != MotionEvent.ACTION_HOVER_EXIT && inside(e);
        setHovered(over);
        return over;
    }

    @Override public boolean performClick() {
        super.performClick();
        open.run();
        return true;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN -> {
                if (!inside(e)) return false;
                if (e.getButtonState() != 0 && !e.isButtonPressed(MotionEvent.BUTTON_PRIMARY)) return true;
                startX = e.getRawX();
                startY = e.getRawY();
                originX = getX();
                originY = getY();
                setPressed(true);
                updateAlpha();
            }
            case MotionEvent.ACTION_MOVE, MotionEvent.ACTION_UP -> {
                if (!isPressed()) return true;
                float dx = e.getRawX() - startX, dy = e.getRawY() - startY;
                if (Math.hypot(dx, dy) > slop) dragging = true;
                if (dragging) move(originX + dx, originY + dy);
                if (e.getActionMasked() == MotionEvent.ACTION_UP) {
                    boolean tap = !dragging && inside(e);
                    if (dragging) {
                        left = getX() < maxX / 2;
                        if (maxY > 0) heightFraction = getY() / maxY;
                    }
                    finishTouch();
                    if (tap) performClick();
                }
            }
            case MotionEvent.ACTION_CANCEL, MotionEvent.ACTION_POINTER_DOWN -> finishTouch();
        }
        return true;
    }

    private void finishTouch() {
        setPressed(false);
        dragging = false;
        dock();
        updateAlpha();
    }

    @Override public void onVisibilityAggregated(boolean visible) {
        super.onVisibilityAggregated(visible);
        if (!visible) {
            setHovered(false);
            finishTouch();
        }
    }

    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (!focus) {
            setHovered(false);
            finishTouch();
        }
    }
}
