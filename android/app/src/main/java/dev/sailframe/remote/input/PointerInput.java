package dev.sailframe.remote.input;

import android.os.Build;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

/** Touch and hardware pointers share the video rectangle, never their gesture state. */
final class PointerInput {
    private static final int LEFT = MotionEvent.BUTTON_PRIMARY;
    private static final int RIGHT = MotionEvent.BUTTON_SECONDARY;
    private static final int MIDDLE = MotionEvent.BUTTON_TERTIARY;
    private static final int BUTTONS = LEFT | RIGHT | MIDDLE;
    private static final int MOVE = 0, VERTICAL = 7, HORIZONTAL = 8;

    private final Controls.Sink sink;
    private final NativeTouch touch;
    private final HuaweiWheel vendorWheel;
    private boolean supportsTouch;
    private int held, motionHeld, width, height;
    private float x = .5f, y = .5f, startX, startY, wheelX, wheelY, slop;
    private boolean padPending, keyRight, mouseLocated;

    PointerInput(Controls.Sink sink) {
        this(sink, HuaweiWheel.supported());
    }

    PointerInput(Controls.Sink sink, boolean detectHuaweiWheel) {
        this.sink = sink;
        touch = new NativeTouch(sink);
        vendorWheel = detectHuaweiWheel ? new HuaweiWheel(this::replay, this::scrollAtPointer) : null;
    }

    void nativeTouch(boolean supported) {
        if (!supported) touch.cancel();
        supportsTouch = supported;
    }

    boolean handle(View view, MotionEvent event) {
        int action = event.getActionMasked();
        boolean mouse = event.isFromSource(InputDevice.SOURCE_MOUSE)
                || event.isFromSource(InputDevice.SOURCE_TOUCHPAD)
                || event.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE;
        boolean canceledPointer = Build.VERSION.SDK_INT >= 33
                && (event.getFlags() & MotionEvent.FLAG_CANCELED) != 0;
        boolean empty = view.getWidth() <= 0 || view.getHeight() <= 0;
        if (!mouse && vendorWheel != null) {
            if (empty) vendorWheel.reset();
            else if (vendorWheel.intercept(view, event)) return true;
        }
        if (action == MotionEvent.ACTION_CANCEL || empty || (mouse && canceledPointer)) {
            if (mouse) releaseMouse();
            else touch.cancel();
            return true;
        }
        if (!mouse) {
            if (!supportsTouch) return event.isFromSource(InputDevice.SOURCE_TOUCHSCREEN);
            return touch.handle(view, event, canceledPointer);
        }
        return mouseEvent(view.getWidth(), view.getHeight(), dragSlop(view), action,
                event.getX(), event.getY(), event.getButtonState(), event.getActionButton(),
                event.isFromSource(InputDevice.SOURCE_TOUCHPAD),
                event.getAxisValue(MotionEvent.AXIS_HSCROLL),
                event.getAxisValue(MotionEvent.AXIS_VSCROLL));
    }

    boolean handleCaptured(int viewW, int viewH, float dragSlopPx, MotionEvent event) {
        int action = event.getActionMasked();
        boolean canceledPointer = Build.VERSION.SDK_INT >= 33
                && (event.getFlags() & MotionEvent.FLAG_CANCELED) != 0;
        if (action == MotionEvent.ACTION_CANCEL || viewW <= 0 || viewH <= 0 || canceledPointer) {
            releaseMouse();
            return true;
        }
        boolean relative = event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE);
        float px;
        float py;
        if (relative) {
            boolean keepPosition = action == MotionEvent.ACTION_SCROLL
                    || (action == MotionEvent.ACTION_BUTTON_RELEASE && event.getX() == 0f && event.getY() == 0f);
            px = keepPosition ? x * viewW : clamp(x * viewW + event.getX(), 0f, viewW);
            py = keepPosition ? y * viewH : clamp(y * viewH + event.getY(), 0f, viewH);
        } else {
            px = clamp(event.getX(), 0f, viewW);
            py = clamp(event.getY(), 0f, viewH);
        }
        return mouseEvent(viewW, viewH, dragSlopPx, action, px, py,
                event.getButtonState(), event.getActionButton(),
                event.isFromSource(InputDevice.SOURCE_TOUCHPAD),
                event.getAxisValue(MotionEvent.AXIS_HSCROLL),
                event.getAxisValue(MotionEvent.AXIS_VSCROLL));
    }

    float pointerX() {
        return x;
    }

    float pointerY() {
        return y;
    }

    boolean hasMouseLocation() {
        return mouseLocated;
    }

    void reset() {
        if (vendorWheel != null) vendorWheel.reset();
        touch.cancel();
        releaseMouse();
    }

    private void replay(View view, MotionEvent event) {
        if (supportsTouch) touch.handle(view, event, false);
    }

    private void scrollAtPointer(float downX, float downY, int ticks) {
        padPending = false;
        if (!mouseLocated) {
            x = downX;
            y = downY;
        }
        sink.pointer(x, y, VERTICAL, ticks);
    }

    private void releaseMouse() {
        keyRight = padPending = mouseLocated = false;
        wheelX = wheelY = 0;
        mouseButtons(0);
    }

    /** Controls has already verified the device and the Linux BTN_RIGHT scan code. */
    boolean rightButton(KeyEvent event) {
        if (event.getAction() == KeyEvent.ACTION_DOWN) {
            if (keyRight || event.getRepeatCount() != 0) return true;
            padPending = false;
            keyRight = true;
        } else if (event.getAction() == KeyEvent.ACTION_UP) {
            if (!keyRight) return true;
            keyRight = false;
        } else {
            return false;
        }
        mouseButtons(motionHeld);
        return true;
    }

    boolean mouseEvent(int viewW, int viewH, float dragSlopPx, int action,
            float px, float py, int buttonState, int actionButton,
            boolean touchpadSource, float hScroll, float vScroll) {
        if (viewW <= 0 || viewH <= 0) {
            releaseMouse();
            return true;
        }
        width = viewW;
        height = viewH;
        switch (action) {
            // ViewGroup synthesizes ENTER for the first MOVE at the same coordinates.
            case MotionEvent.ACTION_HOVER_ENTER -> place(px, py);
            case MotionEvent.ACTION_HOVER_MOVE -> {
                padPending = false;
                int reported = buttonState & BUTTONS;
                if (reported != 0) mouseButtons(reported);
                else if (motionHeld != 0) mouseButtons(0);
                place(px, py);
                sink.pointer(x, y, MOVE, 0);
            }
            case MotionEvent.ACTION_DOWN, MotionEvent.ACTION_BUTTON_PRESS -> {
                place(px, py);
                int reported = buttonState & BUTTONS;
                if (action == MotionEvent.ACTION_BUTTON_PRESS) {
                    padPending = false;
                    reported |= actionButton & BUTTONS;
                } else if (reported != 0) {
                    padPending = false;
                }
                // A buttonless DOWN may precede an explicit right click or a left-button drag.
                if (action == MotionEvent.ACTION_DOWN && held == 0 && reported == 0) {
                    padPending = true;
                    slop = Math.max(1f, dragSlopPx);
                    startX = px;
                    startY = py;
                }
                mouseButtons(motionHeld | reported);
            }
            case MotionEvent.ACTION_MOVE -> {
                int reported = buttonState & BUTTONS;
                if (reported != 0) {
                    padPending = false;
                    mouseButtons(reported);
                } else if (padPending) {
                    if (Math.hypot(px - startX, py - startY) <= slop) return true;
                    padPending = false;
                    mouseButtons(LEFT);
                }
                place(px, py);
                sink.pointer(x, y, MOVE, 0);
            }
            case MotionEvent.ACTION_POINTER_DOWN, MotionEvent.ACTION_POINTER_UP -> {
                int reported = buttonState & BUTTONS;
                if (reported != 0) {
                    padPending = false;
                    mouseButtons(reported);
                }
            }
            case MotionEvent.ACTION_BUTTON_RELEASE -> {
                padPending = false;
                place(px, py);
                int released = actionButton;
                mouseButtons(motionHeld & (released == 0 ? buttonState : ~released));
            }
            case MotionEvent.ACTION_UP -> {
                place(px, py);
                if (padPending) mouseButtons(LEFT);
                padPending = false;
                mouseButtons(0);
            }
            case MotionEvent.ACTION_SCROLL -> {
                padPending = false;
                if (!touchpadSource) place(px, py);
                wheel(hScroll, vScroll);
            }
            default -> { return false; }
        }
        return true;
    }

    static float dragSlop(View view) {
        float density = view.getResources().getDisplayMetrics().density;
        return Math.max(4f, Float.isFinite(density) && density > 0f ? 4f * density : 4f);
    }

    private static float clamp(float v, float min, float max) {
        return Math.max(min, Math.min(max, v));
    }

    private void place(float px, float py) {
        mouseLocated = true;
        x = Math.max(0f, Math.min(1f, px / width));
        y = Math.max(0f, Math.min(1f, py / height));
    }

    // Some mice report the same right press as both a motion and a BTN_RIGHT key.
    private void mouseButtons(int motion) {
        motionHeld = motion;
        int mask = motion | (keyRight ? RIGHT : 0);
        int changed = mask ^ held;
        held = mask;
        // Wire flags are consecutive down/up pairs: left 1/2, right 3/4, middle 5/6.
        for (int bit = LEFT, down = 1; bit <= MIDDLE; bit <<= 1, down += 2) {
            if ((changed & bit) != 0) sink.pointer(x, y, (held & bit) != 0 ? down : down + 1, 0);
        }
    }

    private void wheel(float dx, float dy) {
        if (!Float.isFinite(dx) || !Float.isFinite(dy)) return;
        // A direction change starts a new scroll. Don't spend its first notch
        // cancelling a fractional remainder from the opposite direction.
        wheelX = wheelX * dx < 0 ? dx : wheelX + dx;
        wheelY = wheelY * dy < 0 ? dy : wheelY + dy;
        int horizontal = (int) wheelX, vertical = (int) wheelY;
        wheelX -= horizontal;
        wheelY -= vertical;
        if (horizontal != 0) sink.pointer(x, y, HORIZONTAL, horizontal);
        if (vertical != 0) sink.pointer(x, y, VERTICAL, vertical);
    }
}
