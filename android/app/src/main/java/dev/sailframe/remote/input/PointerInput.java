package dev.sailframe.remote.input;

import android.os.Build;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;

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
    private int held, motionHeld, width, height, slop;
    private float x = .5f, y = .5f, startX, startY, wheelX, wheelY;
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
        width = view.getWidth();
        height = view.getHeight();
        return mouse(view, event, action);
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

    private boolean mouse(View view, MotionEvent e, int action) {
        switch (action) {
            // ViewGroup synthesizes ENTER for the first MOVE at the same coordinates.
            case MotionEvent.ACTION_HOVER_ENTER -> place(e.getX(), e.getY());
            case MotionEvent.ACTION_HOVER_MOVE -> move(e);
            case MotionEvent.ACTION_DOWN, MotionEvent.ACTION_BUTTON_PRESS -> {
                place(e.getX(), e.getY());
                int reported = e.getButtonState() & BUTTONS;
                if (action == MotionEvent.ACTION_BUTTON_PRESS) reported |= e.getActionButton() & BUTTONS;
                // A touchpad's buttonless DOWN may precede an explicit right click.
                padPending = action == MotionEvent.ACTION_DOWN && held == 0 && reported == 0
                        && isTouchpad(e);
                if (padPending) {
                    slop = ViewConfiguration.get(view.getContext()).getScaledTouchSlop();
                    startX = e.getX();
                    startY = e.getY();
                }
                mouseButtons(motionHeld | reported);
            }
            case MotionEvent.ACTION_MOVE -> {
                if (padPending) {
                    if (distance(e) <= slop) return true;
                    padPending = false;
                    mouseButtons(LEFT);
                }
                move(e);
            }
            case MotionEvent.ACTION_BUTTON_RELEASE -> {
                padPending = false;
                place(e.getX(), e.getY());
                int released = e.getActionButton();
                mouseButtons(motionHeld & (released == 0 ? e.getButtonState() : ~released));
            }
            case MotionEvent.ACTION_UP -> {
                place(e.getX(), e.getY());
                if (padPending) mouseButtons(LEFT);
                padPending = false;
                mouseButtons(0);
            }
            case MotionEvent.ACTION_SCROLL -> {
                padPending = false;
                if (!e.isFromSource(InputDevice.SOURCE_TOUCHPAD)) place(e.getX(), e.getY());
                wheel(e.getAxisValue(MotionEvent.AXIS_HSCROLL), e.getAxisValue(MotionEvent.AXIS_VSCROLL));
            }
            default -> { return false; }
        }
        return true;
    }

    private static boolean isTouchpad(MotionEvent e) {
        if (e.isFromSource(InputDevice.SOURCE_TOUCHPAD)
                || e.getToolType(0) == MotionEvent.TOOL_TYPE_FINGER) return true;
        InputDevice device = e.getDevice();
        return device != null && device.supportsSource(InputDevice.SOURCE_TOUCHPAD);
    }

    private double distance(MotionEvent e) {
        return Math.hypot(e.getX() - startX, e.getY() - startY);
    }

    private void place(float px, float py) {
        mouseLocated = true;
        x = Math.max(0f, Math.min(1f, px / width));
        y = Math.max(0f, Math.min(1f, py / height));
    }

    private void move(MotionEvent e) {
        place(e.getX(), e.getY());
        sink.pointer(x, y, MOVE, 0);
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
