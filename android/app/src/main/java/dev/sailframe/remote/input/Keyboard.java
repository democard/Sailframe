package dev.sailframe.remote.input;

import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;

import java.util.LinkedHashMap;
import java.util.function.BooleanSupplier;

/** Down decides the binding, and up always releases that same binding. All calls run on main. */
final class Keyboard {
    private static final long CHORD_MS = 100;
    private final Controls.Sink sink;
    private final BooleanSupplier eligible;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final Runnable commit = this::publishCtrl;
    private final LinkedHashMap<Long, Integer> bindings = new LinkedHashMap<>();
    private boolean fn = true, altEscape;
    private Long pending;
    private long startedAt;

    Keyboard(Controls.Sink sink, BooleanSupplier eligible) {
        this.sink = sink;
        this.eligible = eligible;
    }

    void options(boolean tabletFn, boolean rightAltEsc) {
        if (tabletFn == fn && rightAltEsc == altEscape) return;
        release();
        fn = tabletFn;
        altEscape = rightAltEsc;
    }

    private static long token(KeyEvent e) {
        int key = e.getKeyCode() == KeyEvent.KEYCODE_UNKNOWN ? ~e.getScanCode() : e.getKeyCode();
        return ((long)e.getDeviceId() << 32) | Integer.toUnsignedLong(key);
    }

    boolean handle(KeyEvent event) {
        long id = token(event);
        if (event.getAction() == KeyEvent.ACTION_UP) {
            if (pending != null && pending == id && !event.isCanceled()) publishCtrl();
            return unbind(id);
        }
        if (event.getAction() != KeyEvent.ACTION_DOWN) return false;

        if (event.getRepeatCount() > 0) {
            Integer vk = bindings.get(id);
            if (vk == null) return false;
            if (vk != 0 && !WinKeys.modifier(vk)) sink.key(vk, true);
            return true;
        }
        unbind(id); // A fresh down can follow a lost up on reconnection.

        int mapped = 0;
        if (pending != null) {
            long delta = event.getEventTime() - startedAt;
            if (device(pending) == event.getDeviceId() && delta >= 0 && delta <= CHORD_MS)
                mapped = WinKeys.functionChord(event);
            if (mapped == 0) publishCtrl();
            else cancelPrefix(); // Keep the local Ctrl up consumed without sending a VK_CONTROL.
        }
        if (mapped == 0) mapped = WinKeys.plain(event, fn, altEscape);
        if (mapped == 0) return false;

        if (mapped == WinKeys.CTRL && fn && WinKeys.ctrlAlone(event) && noModifierDown()) {
            pending = id;
            startedAt = event.getEventTime();
            bindings.put(id, 0);
            main.postDelayed(commit, CHORD_MS);
        } else {
            bind(id, mapped);
        }
        return true;
    }

    private boolean noModifierDown() {
        for (int vk : bindings.values()) if (WinKeys.modifier(vk)) return false;
        return true;
    }

    private void publishCtrl() {
        if (pending == null) return;
        long id = pending;
        cancelPrefix();
        if (eligible.getAsBoolean()) bind(id, WinKeys.CTRL);
    }

    private void cancelPrefix() {
        main.removeCallbacks(commit);
        pending = null;
    }

    private void bind(long id, int vk) {
        // Multiple keyboards or both Shift keys may own one Windows key.
        boolean first = !bindings.containsValue(vk);
        bindings.put(id, vk);
        if (first) sink.key(vk, true);
    }

    private boolean unbind(long id) {
        if (pending != null && pending == id) cancelPrefix();
        Integer vk = bindings.remove(id);
        if (vk == null) return false;
        if (vk != 0 && !bindings.containsValue(vk)) sink.key(vk, false);
        return true;
    }

    private static int device(long token) { return (int)(token >> 32); }

    void removeDevice(int id) {
        unwind(id);
    }

    void release() {
        unwind(null);
    }

    private void unwind(Integer deviceId) {
        if (bindings.isEmpty()) return;
        Long[] keys = bindings.keySet().toArray(new Long[0]);
        for (int i = keys.length - 1; i >= 0; --i)
            if (deviceId == null || device(keys[i]) == deviceId) unbind(keys[i]);
    }
}
