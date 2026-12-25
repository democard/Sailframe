package dev.sailframe.remote;

/**
 * One-shot short-window auto-resume gate after briefly leaving a live session.
 * Never retains secrets or spawns background services.
 */
final class BackgroundResume {
    static final long WINDOW_MS = 120_000L;

    private String pendingDeviceId;
    private long armedAtMs;

    void arm(String deviceId, long nowMs) {
        if (deviceId == null || deviceId.isEmpty()) {
            cancel();
            return;
        }
        pendingDeviceId = deviceId;
        armedAtMs = nowMs;
    }

    void cancel() {
        pendingDeviceId = null;
        armedAtMs = 0L;
    }

    String consumeIfReady(long nowMs) {
        String id = pendingDeviceId;
        long armed = armedAtMs;
        cancel();
        if (id == null || nowMs < armed || nowMs - armed > WINDOW_MS) {
            return null;
        }
        return id;
    }
}
