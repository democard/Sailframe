package dev.sailframe.remote.input;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;
import android.hardware.input.InputManager;
import android.os.Build;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

/** Owned by the foreground controller. Bind listeners to the fitted video rectangle. */
public final class Controls implements View.OnTouchListener, View.OnGenericMotionListener, AutoCloseable {
    public interface Sink {
        void key(int vk, boolean down);
        void pointer(float x, float y, int flag, int wheel);
        default void touch(TouchFrame frame) {}
        default void deviceRemoved(int id) {}
    }

    private final Sink sink;
    private final Keyboard keyboard;
    private final PointerInput pointer;
    private Window window;
    private InputManager devices;
    private boolean armed, closed, capturing;

    private final InputManager.InputDeviceListener unplug = new InputManager.InputDeviceListener() {
        @Override public void onInputDeviceAdded(int id) {}
        @Override public void onInputDeviceChanged(int id) {}
        @Override public void onInputDeviceRemoved(int id) {
            keyboard.removeDevice(id);
            pointer.reset();
            sink.deviceRemoved(id);
        }
    };

    public Controls(Sink sink) {
        this.sink = sink;
        keyboard = new Keyboard(sink, this::eligible);
        pointer = new PointerInput(sink);
    }

    public void attach(Window next) {
        if (window == next || closed) return;
        active(false);
        if (devices != null) devices.unregisterInputDeviceListener(unplug);
        window = next;
        devices = next.getContext().getSystemService(InputManager.class);
        devices.registerInputDeviceListener(unplug, null);
    }

    public void options(boolean tabletFn, boolean rightAltEsc) {
        keyboard.options(tabletFn, rightAltEsc);
    }

    /** Host capability. A physical mouse or touchpad remains available independently. */
    public void nativeTouch(boolean supported) {
        pointer.nativeTouch(supported);
    }

    /** The caller grants control only on a live, writable Windows session. */
    public void active(boolean on) {
        if (closed) return;
        armed = on;
        boolean allow = eligible();
        if (!allow) release();
        boolean nativeKeys = allow && nativeCaptureAllowed();
        if (capturing != nativeKeys) {
            capturing = nativeKeys;
            updateCapture();
        }
        KeyCapture.route(this, allow && !nativeKeys);
    }

    private boolean eligible() {
        if (!armed || closed || window == null || !window.getDecorView().hasWindowFocus()) return false;
        if (window.getCallback() instanceof Activity activity)
            return !activity.isFinishing() && !activity.isDestroyed() && !activity.isInPictureInPictureMode();
        return true;
    }

    private boolean nativeCaptureAllowed() {
        return Build.VERSION.SDK_INT >= 36 &&
                Build.VERSION.SDK_INT_FULL >= Build.VERSION_CODES_FULL.BAKLAVA_1 &&
                window.getContext().checkSelfPermission(Manifest.permission.CAPTURE_KEYBOARD)
                        == PackageManager.PERMISSION_GRANTED;
    }

    @android.annotation.SuppressLint("NewApi") // Only a transition into or out of 36.1 capture calls here.
    private void updateCapture() {
        WindowManager.LayoutParams params = window.getAttributes();
        params.setKeyboardCaptureEnabled(capturing);
        window.setAttributes(params);
    }

    boolean filtered(KeyEvent event) {
        return !capturing && dispatch(event);
    }

    public boolean dispatch(KeyEvent event) {
        if (!eligible() ||
                (event.getFlags() & (KeyEvent.FLAG_SOFT_KEYBOARD | KeyEvent.FLAG_VIRTUAL_HARD_KEY)) != 0)
            return false;
        InputDevice device = event.getDevice();
        if (device == null || device.isVirtual()) return false;
        // Some mice report the physical right button as Back, Linux BTN_RIGHT.
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK && event.getScanCode() == 0x111 &&
                (device.supportsSource(InputDevice.SOURCE_MOUSE) ||
                 device.supportsSource(InputDevice.SOURCE_TOUCHPAD))) return pointer.rightButton(event);
        if (!event.isFromSource(InputDevice.SOURCE_KEYBOARD)) return false;
        // Keep tablet power/volume buttons local even when they share keyboard source bits.
        if (device.getKeyboardType() != InputDevice.KEYBOARD_TYPE_ALPHABETIC &&
                !(Build.VERSION.SDK_INT >= 29 && device.isExternal())) return false;
        return keyboard.handle(event);
    }

    @Override public boolean onTouch(View v, MotionEvent e) {
        return eligible() && pointer.handle(v, e);
    }

    @Override public boolean onGenericMotion(View v, MotionEvent e) {
        return eligible() && pointer.handle(v, e);
    }

    public boolean onCapturedPointer(View v, MotionEvent e) {
        return eligible() && pointer.handleCaptured(v.getWidth(), v.getHeight(), PointerInput.dragSlop(v), e);
    }

    public float pointerX() {
        return pointer.pointerX();
    }

    public float pointerY() {
        return pointer.pointerY();
    }

    public boolean hasPointerLocation() {
        return pointer.hasMouseLocation();
    }

    public void releasePointer() {
        pointer.reset();
    }

    public static boolean accessibilityEnabled(Context context) {
        return KeyCapture.enabled(context);
    }

    public void release() {
        keyboard.release();
        pointer.reset();
    }

    @Override public void close() {
        if (closed) return;
        active(false);
        closed = true;
        if (devices != null) devices.unregisterInputDeviceListener(unplug);
        devices = null;
        window = null;
    }
}
