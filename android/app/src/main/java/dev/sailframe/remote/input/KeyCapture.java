package dev.sailframe.remote.input;

import android.accessibilityservice.AccessibilityService;
import android.accessibilityservice.AccessibilityServiceInfo;
import android.content.ComponentName;
import android.content.Context;
import android.view.KeyEvent;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityManager;

import java.lang.ref.WeakReference;

/** Optional hardware shortcut fallback. Service and window callbacks share the main thread. */
public final class KeyCapture extends AccessibilityService {
    private static WeakReference<Controls> route = new WeakReference<>(null);
    private static WeakReference<KeyCapture> running = new WeakReference<>(null);

    static boolean enabled(Context context) {
        var manager = context.getSystemService(AccessibilityManager.class);
        var name = new ComponentName(context, KeyCapture.class);
        for (var service : manager.getEnabledAccessibilityServiceList(
                AccessibilityServiceInfo.FEEDBACK_ALL_MASK)) {
            if (name.equals(ComponentName.unflattenFromString(service.getId()))) return true;
        }
        return false;
    }

    static void route(Controls owner, boolean enable) {
        Controls previous = route.get();
        if (enable) {
            if (previous == owner) return;
            if (previous != null) previous.release();
            route = new WeakReference<>(owner);
        } else {
            if (previous != owner) return;
            route.clear();
        }
        KeyCapture service = running.get();
        if (service != null) service.updateFilter(enable);
    }

    @Override protected void onServiceConnected() {
        running = new WeakReference<>(this);
        updateFilter(route.get() != null);
    }

    // Request the global filter only for the lifetime of an eligible foreground session.
    private void updateFilter(boolean requested) {
        AccessibilityServiceInfo info = getServiceInfo();
        int filter = AccessibilityServiceInfo.FLAG_REQUEST_FILTER_KEY_EVENTS;
        if (info == null || ((info.flags & filter) != 0) == requested) return;
        info.packageNames = new String[]{getPackageName()};
        info.flags = requested ? info.flags | filter : info.flags & ~filter;
        setServiceInfo(info);
    }

    @Override protected boolean onKeyEvent(KeyEvent event) {
        Controls current = route.get();
        return current != null && current.filtered(event);
    }

    @Override public void onAccessibilityEvent(AccessibilityEvent ignored) {}

    @Override public void onInterrupt() {
        Controls current = route.get();
        if (current != null) current.release();
    }

    @Override public void onDestroy() {
        if (running.get() == this) {
            running.clear();
            onInterrupt();
        }
        super.onDestroy();
    }
}
