package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.MATCH_PARENT;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.os.SystemClock;
import android.util.SparseArray;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;
import dev.sailframe.remote.engine.CursorImage;
import dev.sailframe.remote.engine.CursorState;
import dev.sailframe.remote.input.Controls;
import java.util.LinkedHashMap;
import java.util.Map;

/** Fitted video, remote-only cursor and Android hardware pointer share the same pixel scale. */
final class DesktopView extends FrameLayout {
    private static final int NO_DEVICE = Integer.MIN_VALUE;
    private final Controls controls;
    private final ImageView remote;
    private final Map<String, Sprite> images = new LinkedHashMap<>() {
        @Override protected boolean removeEldestEntry(Map.Entry<String, Sprite> eldest) {
            return size() > 32;
        }
    };
    private CursorState.Mode mode = CursorState.Mode.REMOTE;
    private Sprite sprite;
    private String imageId = "";
    private int shape, desktopWidth, mouseDevice = NO_DEVICE;
    private float x = Float.NaN, y = Float.NaN;
    private float edgeX, edgeY;
    private boolean inLetterbox;
    private boolean primaryDragActive;
    private boolean captureAllowed;
    private boolean pointerCaptured;
    private boolean showingFallback;
    private Bitmap fallbackBitmap;
    private long lastMouse = -1;
    private long suppressMouseUntilMs;
    private final SparseArray<PointerIcon> systemIcons = new SparseArray<>();
    private final Runnable missingImage = () -> {
        if (!primaryDragActive) select(null);
    };

    DesktopView(Ui ui, View video, Controls controls) {
        super(ui.context);
        this.controls = controls;
        addView(video, MATCH_PARENT, MATCH_PARENT);
        remote = new ImageView(getContext());
        remote.setScaleType(ImageView.ScaleType.FIT_XY);
        remote.setPivotX(0);
        remote.setPivotY(0);
        remote.setVisibility(INVISIBLE);
        addView(remote, 1, 1);
        setFocusable(true);
        setFocusableInTouchMode(true);
        setMotionEventSplittingEnabled(false);
        setOnTouchListener((v, event) -> {
            if (mouse(event)) {
                if (getParent() instanceof android.view.ViewGroup parent &&
                        localOverlayAt(parent, event.getX() + getX(), event.getY() + getY()))
                    return false;
                if (SystemClock.uptimeMillis() < suppressMouseUntilMs) return true;
            }
            observePointer(event);
            mayCapture(event, false);
            return controls.onTouch(v, event);
        });
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (mouse(event)) {
            if (getParent() instanceof android.view.ViewGroup parent &&
                    localOverlayAt(parent, event.getX() + getX(), event.getY() + getY()))
                return super.dispatchGenericMotionEvent(event);
            int action = event.getActionMasked();
            if (SystemClock.uptimeMillis() < suppressMouseUntilMs &&
                    (action == MotionEvent.ACTION_BUTTON_PRESS || action == MotionEvent.ACTION_BUTTON_RELEASE))
                return true;
        }
        observePointer(event);
        mayCapture(event, true);
        return controls.onGenericMotion(this, event) || super.dispatchGenericMotionEvent(event);
    }

    @Override public boolean onCapturedPointerEvent(MotionEvent event) {
        if (!captureAllowed || !hasWindowFocus() || !isShown()
                || getWidth() <= 0 || getHeight() <= 0) {
            return false;
        }
        if (!hasLetterbox()) {
            releaseCapture();
            return false;
        }
        observeCaptured(event);
        boolean handled = controls.onCapturedPointer(this, event);
        updateCursor();
        return handled || super.onCapturedPointerEvent(event);
    }

    @Override public void onPointerCaptureChange(boolean hasCapture) {
        super.onPointerCaptureChange(hasCapture);
        pointerCaptured = hasCapture;
        if (hasCapture) {
            inLetterbox = false;
        } else {
            primaryDragActive = false;
        }
        updateCursor();
    }

    void suppressMouseBriefly() {
        suppressMouseUntilMs = SystemClock.uptimeMillis() + 180;
        primaryDragActive = false;
    }

    void setCaptureAllowed(boolean allowed) {
        captureAllowed = allowed;
        if (!allowed) releaseCapture();
    }

    void releaseCapture() {
        pointerCaptured = false;
        if (hasPointerCapture()) releasePointerCapture();
        updateCursor();
    }

    boolean hasLetterbox() {
        if (!(getParent() instanceof View parent) || getWidth() <= 0 || getHeight() <= 0) return false;
        return getWidth() + 1 < parent.getWidth() || getHeight() + 1 < parent.getHeight();
    }

    private void mayCapture(MotionEvent event, boolean checkOverlay) {
        if (!captureAllowed || pointerCaptured || hasPointerCapture()
                || !hasWindowFocus() || !isShown() || !hasLetterbox() || !isPureMouse(event)) {
            return;
        }
        if (checkOverlay && getParent() instanceof android.view.ViewGroup parent
                && localOverlayAt(parent, event.getX() + getX(), event.getY() + getY())) {
            return;
        }
        if (!isFocused()) requestFocus();
        requestPointerCapture();
    }

    private static boolean isPureMouse(MotionEvent event) {
        if (event.isFromSource(InputDevice.SOURCE_TOUCHPAD)
                || event.getToolType(0) == MotionEvent.TOOL_TYPE_FINGER) {
            return false;
        }
        if (!event.isFromSource(InputDevice.SOURCE_MOUSE)) return false;
        InputDevice device = event.getDevice();
        return device == null || !device.supportsSource(InputDevice.SOURCE_TOUCHPAD);
    }

    private void observeCaptured(MotionEvent event) {
        long now = SystemClock.uptimeMillis();
        updatePrimaryDrag(event);
        mouseDevice = event.getDeviceId();
        lastMouse = now;
        inLetterbox = false;
    }

    private void updatePrimaryDrag(MotionEvent event) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_BUTTON_PRESS) {
            primaryDragActive = event.isButtonPressed(MotionEvent.BUTTON_PRIMARY);
        } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            primaryDragActive = false;
        } else if (action == MotionEvent.ACTION_BUTTON_RELEASE) {
            primaryDragActive = (event.getButtonState() & MotionEvent.BUTTON_PRIMARY) != 0;
        }
    }

    /** Bind the surrounding fit margins, not the floating controls placed above them. */
    void letterbox(View surrounding) {
        // Android's hardware pointer otherwise remains visible over non-desktop pixels.
        // Interactive child views (the orb and local menus) keep their own pointer icons.
        surrounding.setPointerIcon(system(PointerIcon.TYPE_NULL));
        surrounding.setOnHoverListener((v, event) -> {
            if (!hasWindowFocus() || !isShown() || !mouse(event)
                    || getWidth() <= 0 || getHeight() <= 0) return false;
            // The listener is attached to the session container, which receives hover
            // before child dispatch. Let visible local overlays (for example the orb)
            // own their region instead of leaking those hover positions to Windows.
            if (localOverlayAt(surrounding, event.getX(), event.getY())) return false;
            float px = event.getX() - getX(), py = event.getY() - getY();
            if (inside(px, py)) return false;
            int action = event.getActionMasked();
            if (action != MotionEvent.ACTION_HOVER_ENTER
                    && action != MotionEvent.ACTION_HOVER_MOVE) return false;
            MotionEvent local = MotionEvent.obtain(event);
            try {
                local.offsetLocation(-getX(), -getY());
                // ENTER only seeds PointerInput's position; send the edge to Windows now.
                local.setAction(MotionEvent.ACTION_HOVER_MOVE);
                observePointer(local);
                mayCapture(local, false);
                return controls.onGenericMotion(this, local);
            } finally {
                local.recycle();
            }
        });
        surrounding.setOnTouchListener((v, event) -> forwardLetterbox(surrounding, event, true));
        surrounding.setOnGenericMotionListener(
                (v, event) -> forwardLetterbox(surrounding, event, false));
    }

    private boolean forwardLetterbox(View surrounding, MotionEvent event, boolean touch) {
        // Only edge hover maps to the remote desktop. Margin clicks, wheel and touch
        // stay local; a drag that began inside the video is still delivered to this view.
        int action = event.getActionMasked();
        if (touch || !hasWindowFocus() || !isShown() || !mouse(event)
                || (action != MotionEvent.ACTION_HOVER_ENTER
                && action != MotionEvent.ACTION_HOVER_MOVE)
                || getWidth() <= 0 || getHeight() <= 0) return false;
        if (localOverlayAt(surrounding, event.getX(), event.getY())) return false;
        MotionEvent local = MotionEvent.obtain(event);
        try {
            local.offsetLocation(-getX(), -getY());
            observePointer(local);
            mayCapture(local, false);
            return controls.onGenericMotion(this, local);
        } finally {
            local.recycle();
        }
    }

    private boolean localOverlayAt(View surrounding, float x, float y) {
        if (!(surrounding instanceof android.view.ViewGroup group)) return false;
        for (int i = group.getChildCount() - 1; i >= 0; --i) {
            View child = group.getChildAt(i);
            if (child == this || child.getVisibility() != VISIBLE || child.getAlpha() <= 0f)
                continue;
            float left = child.getX();
            float top = child.getY();
            float right = left + child.getWidth() * child.getScaleX();
            float bottom = top + child.getHeight() * child.getScaleY();
            if (x >= left && x < right && y >= top && y < bottom) return true;
        }
        return false;
    }

    private boolean inside(float px, float py) {
        return px >= 0 && py >= 0 && px < getWidth() && py < getHeight();
    }

    private static boolean mouse(MotionEvent event) {
        return event.isFromSource(InputDevice.SOURCE_MOUSE)
                || event.isFromSource(InputDevice.SOURCE_TOUCHPAD)
                || event.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE;
    }

    private void observePointer(MotionEvent event) {
        if (!mouse(event)) return;
        long now = SystemClock.uptimeMillis();
        updatePrimaryDrag(event);
        boolean resume = mouseDevice != event.getDeviceId()
                || (mode == CursorState.Mode.WHILE_POINTING && now - lastMouse >= 1500);
        mouseDevice = event.getDeviceId();
        lastMouse = now;
        boolean outside = getWidth() > 0 && getHeight() > 0
                && !inside(event.getX(), event.getY());
        boolean crossed = outside != inLetterbox;
        inLetterbox = outside;
        if (outside) {
            edgeX = Math.max(0, Math.min(1, event.getX() / getWidth()));
            edgeY = Math.max(0, Math.min(1, event.getY() / getHeight()));
        }
        // Motion is composed by Android, without invalidating or moving a view per sample.
        // Only outside the video do we pin a clipped software cursor to its nearest edge.
        if (resume || crossed || outside) updateCursor();
    }

    void deviceRemoved(int id) {
        if (mouseDevice != id) return;
        mouseDevice = NO_DEVICE;
        lastMouse = -1;
        inLetterbox = false;
        primaryDragActive = false;
        releaseCapture();
    }

    void desktopWidth(int pixels) {
        desktopWidth = pixels;
        updateCursor();
    }

    void store(CursorImage image) {
        if (images.containsKey(image.id)) return;
        Sprite incoming = new Sprite(image);
        images.put(image.id, incoming);
        if (image.id.equals(imageId)) select(incoming);
    }

    void synchronize(CursorState state) {
        if (state.mode != CursorState.Mode.UNCHANGED) mode = state.mode;
        if (Float.isFinite(state.x) && Float.isFinite(state.y)) {
            x = Math.max(0, Math.min(1, state.x));
            y = Math.max(0, Math.min(1, state.y));
        }
        if (state.mode == CursorState.Mode.REMOTE) {
            shape = state.shape;
            if (!state.imageId.equals(imageId)) {
                imageId = state.imageId;
                removeCallbacks(missingImage);
                Sprite next = images.get(imageId);
                if (next != null || sprite == null) {
                    select(next);
                    return;
                }
                // State and image travel on separate streams. Keep the last good cursor
                // briefly instead of flashing a system arrow between two Windows shapes.
                postDelayed(missingImage, 120);
            }
        }
        updateCursor();
    }

    private void select(Sprite next) {
        removeCallbacks(missingImage);
        sprite = next;
        if (next != null) {
            showingFallback = false;
            Bitmap bitmap = next.image.bitmap;
            remote.setImageBitmap(bitmap);
            LayoutParams p = (LayoutParams) remote.getLayoutParams();
            if (p.width != bitmap.getWidth() || p.height != bitmap.getHeight()) {
                p.width = bitmap.getWidth();
                p.height = bitmap.getHeight();
                remote.setLayoutParams(p);
            }
        } else if (!pointerCaptured) {
            showingFallback = false;
            remote.setImageDrawable(null);
        }
        updateCursor();
    }

    @Override protected void onDetachedFromWindow() {
        removeCallbacks(missingImage);
        releaseCapture();
        images.clear();
        sprite = null;
        showingFallback = false;
        remote.setImageDrawable(null);
        if (fallbackBitmap != null) {
            fallbackBitmap.recycle();
            fallbackBitmap = null;
        }
        super.onDetachedFromWindow();
    }

    @Override protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        if (pointerCaptured && !hasLetterbox()) releaseCapture();
        updateCursor();
    }

    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (!focus) releaseCapture();
        else updateCursor();
    }

    @Override public PointerIcon onResolvePointerIcon(MotionEvent event, int index) {
        return getPointerIcon();
    }

    private void updateCursor() {
        boolean captured = pointerCaptured || hasPointerCapture();
        pointerCaptured = captured;
        boolean mouse = mouseDevice != NO_DEVICE || captured;
        boolean visible = switch (mode) {
            case REMOTE -> true;
            case NO_HOST_MOUSE -> mouse;
            case WHILE_POINTING -> mouse && (captured || SystemClock.uptimeMillis() - lastMouse < 1500);
            default -> false;
        };
        boolean drawable = sprite != null && getWidth() > 0;
        boolean software = getWidth() > 0 && (captured
                || (drawable && (inLetterbox || (!mouse && Float.isFinite(x)))));
        PointerIcon icon;
        if (!hasWindowFocus()) icon = system(PointerIcon.TYPE_ARROW);
        else if (!visible || software || inLetterbox) icon = system(PointerIcon.TYPE_NULL);
        else if (mouse && drawable) icon = sprite.hardware(scale(sprite.image));
        else icon = system(fallbackIcon(shape));
        if (getPointerIcon() != icon) setPointerIcon(icon);

        // Pointer capture, a host-operated cursor, or a mouse held at the letterbox edge
        // uses the software image layer clipped strictly to the video rectangle.
        if (!software || !hasWindowFocus() || !visible) {
            if (remote.getVisibility() != INVISIBLE) remote.setVisibility(INVISIBLE);
            return;
        }
        float scale;
        float hotX;
        float hotY;
        if (drawable) {
            if (showingFallback) {
                showingFallback = false;
                remote.setImageBitmap(sprite.image.bitmap);
                LayoutParams p = (LayoutParams) remote.getLayoutParams();
                int bw = sprite.image.bitmap.getWidth();
                int bh = sprite.image.bitmap.getHeight();
                if (p.width != bw || p.height != bh) {
                    p.width = bw;
                    p.height = bh;
                    remote.setLayoutParams(p);
                }
            }
            scale = scale(sprite.image);
            hotX = sprite.image.hotX * scale;
            hotY = sprite.image.hotY * scale;
        } else {
            Bitmap arrow = fallbackArrow();
            if (!showingFallback) {
                showingFallback = true;
                remote.setImageBitmap(arrow);
                LayoutParams p = (LayoutParams) remote.getLayoutParams();
                if (p.width != arrow.getWidth() || p.height != arrow.getHeight()) {
                    p.width = arrow.getWidth();
                    p.height = arrow.getHeight();
                    remote.setLayoutParams(p);
                }
            }
            scale = 1f;
            hotX = 1f;
            hotY = 1f;
        }
        float cx = captured && controls.hasPointerLocation()
                ? controls.pointerX()
                : (captured ? (Float.isFinite(x) ? x : 0.5f) : (inLetterbox ? edgeX : x));
        float cy = captured && controls.hasPointerLocation()
                ? controls.pointerY()
                : (captured ? (Float.isFinite(y) ? y : 0.5f) : (inLetterbox ? edgeY : y));
        if (!Float.isFinite(cx) || !Float.isFinite(cy)) {
            if (remote.getVisibility() != INVISIBLE) remote.setVisibility(INVISIBLE);
            return;
        }
        remote.setScaleX(scale);
        remote.setScaleY(scale);
        remote.setTranslationX(cx * (getWidth() - 1) - hotX);
        remote.setTranslationY(cy * (getHeight() - 1) - hotY);
        if (remote.getVisibility() != VISIBLE) remote.setVisibility(VISIBLE);
    }

    private Bitmap fallbackArrow() {
        if (fallbackBitmap != null) return fallbackBitmap;
        float d = Math.max(1f, getResources().getDisplayMetrics().density);
        int size = Math.max(18, Math.round(22f * d));
        Bitmap bmp = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(bmp);
        Path arrow = new Path();
        arrow.moveTo(1f, 1f);
        arrow.lineTo(1f, size * 0.82f);
        arrow.lineTo(size * 0.28f, size * 0.62f);
        arrow.lineTo(size * 0.48f, size * 0.94f);
        arrow.lineTo(size * 0.60f, size * 0.87f);
        arrow.lineTo(size * 0.40f, size * 0.55f);
        arrow.lineTo(size * 0.72f, size * 0.52f);
        arrow.close();
        Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        fill.setStyle(Paint.Style.FILL);
        fill.setColor(Color.WHITE);
        Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeWidth(Math.max(1.5f, 1.4f * d));
        stroke.setStrokeJoin(Paint.Join.ROUND);
        stroke.setColor(Color.BLACK);
        canvas.drawPath(arrow, fill);
        canvas.drawPath(arrow, stroke);
        fallbackBitmap = bmp;
        return bmp;
    }

    private PointerIcon system(int type) {
        PointerIcon cached = systemIcons.get(type);
        if (cached == null) {
            cached = PointerIcon.getSystemIcon(getContext(), type);
            systemIcons.put(type, cached);
        }
        return cached;
    }

    private float scale(CursorImage image) {
        float density = getResources().getDisplayMetrics().density;
        float ratio = desktopWidth > 0 ? (float) getWidth() / desktopWidth : density / image.scale;
        return Math.min(ratio, 256f / Math.max(image.bitmap.getWidth(), image.bitmap.getHeight()));
    }

    private static final class Sprite {
        final CursorImage image;
        private PointerIcon icon;
        private float scale;

        Sprite(CursorImage image) {
            this.image = image;
        }

        PointerIcon hardware(float ratio) {
            if (icon != null && scale == ratio) return icon;
            Bitmap src = image.bitmap;
            int w = Math.max(1, Math.round(src.getWidth() * ratio));
            int h = Math.max(1, Math.round(src.getHeight() * ratio));
            // Windows accepts trailing-edge hotspots. Android requires a pixel inside the bitmap.
            icon = PointerIcon.create(Bitmap.createScaledBitmap(src, w, h, true),
                    Math.min(w - 1, image.hotX * ratio), Math.min(h - 1, image.hotY * ratio));
            scale = ratio;
            return icon;
        }
    }

    // A host without a bitmap can still identify standard pointer roles.
    private static int fallbackIcon(int shape) {
        return switch (shape) {
            case 2 -> PointerIcon.TYPE_HELP;
            case 3 -> PointerIcon.TYPE_HAND;
            case 4, 5 -> PointerIcon.TYPE_WAIT;
            case 6 -> PointerIcon.TYPE_CROSSHAIR;
            case 7 -> PointerIcon.TYPE_TEXT;
            case 8 -> PointerIcon.TYPE_ALIAS;
            case 9 -> PointerIcon.TYPE_COPY;
            case 10 -> PointerIcon.TYPE_ALL_SCROLL;
            case 11, 12 -> PointerIcon.TYPE_NO_DROP;
            case 13 -> PointerIcon.TYPE_GRAB;
            case 14 -> PointerIcon.TYPE_GRABBING;
            case 15, 18, 20, 25 -> PointerIcon.TYPE_HORIZONTAL_DOUBLE_ARROW;
            case 16, 17, 19, 26 -> PointerIcon.TYPE_VERTICAL_DOUBLE_ARROW;
            case 21, 24, 27 -> PointerIcon.TYPE_TOP_RIGHT_DIAGONAL_DOUBLE_ARROW;
            case 22, 23, 28 -> PointerIcon.TYPE_TOP_LEFT_DIAGONAL_DOUBLE_ARROW;
            default -> PointerIcon.TYPE_ARROW;
        };
    }
}
