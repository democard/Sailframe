package dev.sailframe.remote.input;

import android.os.Build;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import java.util.function.BiConsumer;

/** Some Huawei and Honor firmware sends wheel notches as a device-zero touchscreen stroke. */
final class HuaweiWheel {
    interface Output {
        void scroll(float x, float y, int ticks);
    }

    private static final int MAX_GAP_MS = 50;
    private static final float PIXEL = 1f;
    private final BiConsumer<View, MotionEvent> touch;
    private final Output wheel;
    private final Runnable timeout = this::replay;
    private View view;
    private MotionEvent down, firstMove;
    private long lastTime;
    private float anchorX, anchorY, lastY, pitch, remainder;
    private int direction;
    private boolean rolling;

    HuaweiWheel(BiConsumer<View, MotionEvent> touch, Output wheel) {
        this.touch = touch;
        this.wheel = wheel;
    }

    static boolean supported() {
        return supported(Build.BRAND) || supported(Build.MANUFACTURER);
    }

    private static boolean supported(String name) {
        return "Huawei".equalsIgnoreCase(name) || "Honor".equalsIgnoreCase(name);
    }

    boolean intercept(View target, MotionEvent event) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) reset();
        if (event.getDeviceId() != 0 || !event.isFromSource(InputDevice.SOURCE_TOUCHSCREEN)) return false;
        boolean candidate = event.getPointerCount() == 1
                && event.getToolType(0) == MotionEvent.TOOL_TYPE_UNKNOWN;
        if (action == MotionEvent.ACTION_DOWN) {
            if (!candidate || !Float.isFinite(event.getX()) || !Float.isFinite(event.getY())
                    || event.getX() < 0 || event.getX() > target.getWidth()
                    || event.getY() < 0 || event.getY() > target.getHeight()) return false;
            view = target;
            pitch = Math.round(64 * view.getResources().getDisplayMetrics().density);
            anchorX = event.getX();
            anchorY = lastY = event.getY();
            lastTime = event.getEventTime();
            down = MotionEvent.obtain(event);
            view.postDelayed(timeout, MAX_GAP_MS);
            return true;
        }
        if (view == null) return false;
        if (action == MotionEvent.ACTION_MOVE && candidate && readSamples(event)) return true;
        if (rolling || action == MotionEvent.ACTION_CANCEL) {
            reset();
            return true;
        }
        // Ordinary injected taps, drags and multi-touch must retain their original DOWN.
        replay();
        return false;
    }

    private boolean readSamples(MotionEvent event) {
        int count = event.getHistorySize();
        for (int i = 0; i <= count; i++) {
            float x = i == count ? event.getX() : event.getHistoricalX(i);
            float y = i == count ? event.getY() : event.getHistoricalY(i);
            float dy = y - lastY;
            if (!Float.isFinite(x) || !Float.isFinite(dy) || Math.abs(x - anchorX) > PIXEL) return false;
            if (rolling) {
                accumulate(dy);
            } else {
                long time = i == count ? event.getEventTime() : event.getHistoricalEventTime(i);
                if (time < lastTime || time - lastTime > MAX_GAP_MS
                        || Math.abs(Math.abs(dy) - pitch / 2) > PIXEL) return false;
                lastTime = time;
                int sign = dy > 0 ? 1 : -1;
                if (direction == 0) {
                    direction = sign;
                } else {
                    if (sign != direction) return false;
                    rolling = true;
                    discard();
                    emit(sign);
                }
            }
            lastY = y;
        }
        if (!rolling) {
            firstMove = MotionEvent.obtain(event);
            view.removeCallbacks(timeout);
            view.postDelayed(timeout, MAX_GAP_MS);
        }
        return true;
    }

    private void accumulate(float dy) {
        if (dy * remainder < 0) remainder = 0;
        remainder += dy;
        int ticks = (int) ((remainder + Math.copySign(PIXEL, remainder)) / pitch);
        if (ticks == 0) return;
        remainder -= ticks * pitch;
        if (Math.abs(remainder) <= PIXEL) remainder = 0;
        emit(ticks);
    }

    private void emit(int ticks) {
        wheel.scroll(anchorX / view.getWidth(), anchorY / view.getHeight(), ticks);
    }

    private void replay() {
        if (down == null) return;
        try {
            touch.accept(view, down);
            if (firstMove != null) touch.accept(view, firstMove);
        } finally {
            reset();
        }
    }

    private void discard() {
        view.removeCallbacks(timeout);
        if (down != null) down.recycle();
        if (firstMove != null) firstMove.recycle();
        down = firstMove = null;
    }

    void reset() {
        if (view == null) return;
        discard();
        view = null;
        rolling = false;
        direction = 0;
        remainder = 0;
    }
}
