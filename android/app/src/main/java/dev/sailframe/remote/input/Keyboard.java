package dev.sailframe.remote.input;

import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.KeyEvent;

import java.util.LinkedHashMap;
import java.util.function.BooleanSupplier;

/** Down decides the binding, and up always releases that same binding. All calls run on main. */
final class Keyboard {
    private static final long CHORD_MS = 100;
    static final long REPEAT_DELAY_MS = 400;
    static final long REPEAT_INTERVAL_MS = 35;
    static final long OS_REPEAT_DEDUP_MS = 25;

    interface Scheduler {
        void postDelayed(Runnable task, long delayMs);
        void removeCallbacks(Runnable task);
        long nowMs();
    }

    private final Controls.Sink sink;
    private final BooleanSupplier eligible;
    private final Scheduler scheduler;
    private final Runnable commit = this::publishCtrl;
    private final Runnable repeatTick = this::onRepeatTick;
    private final LinkedHashMap<Long, Integer> bindings = new LinkedHashMap<>();
    private boolean fn = true, altEscape;
    private Long pending;
    private long startedAt;
    private Long repeatingId;
    private int repeatingVk;
    private boolean osRepeatSeen;
    private long lastSyntheticAt = -1;

    Keyboard(Controls.Sink sink, BooleanSupplier eligible) {
        this(sink, eligible, mainScheduler());
    }

    Keyboard(Controls.Sink sink, BooleanSupplier eligible, Scheduler scheduler) {
        this.sink = sink;
        this.eligible = eligible;
        this.scheduler = scheduler;
    }

    private static Scheduler mainScheduler() {
        Handler main = new Handler(Looper.getMainLooper());
        return new Scheduler() {
            @Override public void postDelayed(Runnable task, long delayMs) {
                main.postDelayed(task, delayMs);
            }
            @Override public void removeCallbacks(Runnable task) {
                main.removeCallbacks(task);
            }
            @Override public long nowMs() {
                return SystemClock.uptimeMillis();
            }
        };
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
        return handleEvent(token(event), event.getAction(), event.getRepeatCount(),
                event.getEventTime(), event.isCanceled(), event);
    }

    boolean handleEvent(long id, int action, int repeatCount, long eventTime,
                        boolean canceled, KeyEvent raw) {
        if (action == KeyEvent.ACTION_UP) {
            if (pending != null && pending == id && !canceled) publishCtrl();
            return unbind(id);
        }
        if (action != KeyEvent.ACTION_DOWN) return false;

        if (repeatCount > 0) {
            Integer vk = bindings.get(id);
            if (vk == null) return false;
            if (repeatingId != null && repeatingId == id) {
                osRepeatSeen = true;
                scheduler.removeCallbacks(repeatTick);
            }
            if (vk != 0 && WinKeys.repeatable(vk)) {
                long now = scheduler.nowMs();
                if (lastSyntheticAt < 0 || now - lastSyntheticAt >= OS_REPEAT_DEDUP_MS) {
                    sink.key(vk, true);
                }
            }
            return true;
        }
        unbind(id); // A fresh down can follow a lost up on reconnection.

        int mapped = 0;
        if (pending != null) {
            long delta = eventTime - startedAt;
            if (device(pending) == device(id) && delta >= 0 && delta <= CHORD_MS && raw != null)
                mapped = WinKeys.functionChord(raw);
            if (mapped == 0) publishCtrl();
            else cancelPrefix(); // Keep the local Ctrl up consumed without sending a VK_CONTROL.
        }
        if (mapped == 0 && raw != null) mapped = WinKeys.plain(raw, fn, altEscape);
        if (mapped == 0) return false;

        if (mapped == WinKeys.CTRL && fn && raw != null && WinKeys.ctrlAlone(raw) && noModifierDown()) {
            pending = id;
            startedAt = eventTime;
            bindings.put(id, 0);
            scheduler.postDelayed(commit, CHORD_MS);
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
        scheduler.removeCallbacks(commit);
        pending = null;
    }

    private void startRepeat(long id, int vk) {
        stopRepeat();
        if (!WinKeys.repeatable(vk)) return;
        repeatingId = id;
        repeatingVk = vk;
        osRepeatSeen = false;
        lastSyntheticAt = -1;
        scheduler.postDelayed(repeatTick, REPEAT_DELAY_MS);
    }

    private void stopRepeat() {
        scheduler.removeCallbacks(repeatTick);
        repeatingId = null;
        repeatingVk = 0;
        osRepeatSeen = false;
        lastSyntheticAt = -1;
    }

    private void onRepeatTick() {
        if (repeatingId == null || osRepeatSeen) {
            stopRepeat();
            return;
        }
        if (!eligible.getAsBoolean()) {
            release();
            return;
        }
        Integer current = bindings.get(repeatingId);
        if (current == null || current != repeatingVk) {
            stopRepeat();
            return;
        }
        lastSyntheticAt = scheduler.nowMs();
        sink.key(repeatingVk, true);
        scheduler.postDelayed(repeatTick, REPEAT_INTERVAL_MS);
    }

    void bind(long id, int vk) {
        // Multiple keyboards or both Shift keys may own one Windows key.
        boolean first = !bindings.containsValue(vk);
        bindings.put(id, vk);
        if (first) sink.key(vk, true);
        if (WinKeys.repeatable(vk)) startRepeat(id, vk);
    }

    private boolean unbind(long id) {
        if (pending != null && pending == id) cancelPrefix();
        if (repeatingId != null && repeatingId == id) stopRepeat();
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
        stopRepeat();
        unwind(null);
    }

    private void unwind(Integer deviceId) {
        if (bindings.isEmpty()) return;
        Long[] keys = bindings.keySet().toArray(new Long[0]);
        for (int i = keys.length - 1; i >= 0; --i)
            if (deviceId == null || device(keys[i]) == deviceId) unbind(keys[i]);
    }
}
