package dev.sailframe.remote.video;

/** One dirty bit, never a queue. Times are Choreographer's vsync timestamps in nanoseconds. */
final class FramePacer {
    private static final long SECOND = 1_000_000_000L;
    // Don't miss an entire refresh because an otherwise on-time vsync was a fraction early.
    private static final long EARLY = 500_000L;
    private boolean dirty;
    private int cadence;
    private long last, remainder;

    /** Only the first arrival since a swap needs to post a callback. */
    boolean offer() {
        if (dirty) return false;
        dirty = true;
        return true;
    }

    boolean pending() {
        return dirty;
    }

    boolean take(long vsync, int fps) {
        if (!dirty) return false;
        if (cadence != 0) {
            // Scale elapsed time by fps: one frame always costs SECOND units. Carry the
            // fractional overshoot, so e.g. 90 on 144 Hz doesn't round down to 72 fps.
            long elapsed = Math.min(2 * SECOND, vsync - last) * fps;
            long late = elapsed + (cadence == fps ? remainder : 0) - SECOND;
            if (late < -EARLY * fps) return false;
            // Short delays can be from quantizing both source and display clocks. Reset
            // after two whole intervals or a rate change: never bank credit while idle.
            remainder = cadence != fps || elapsed >= 2 * SECOND || late >= 2 * SECOND ? 0 : late;
        }
        cadence = fps;
        last = vsync;
        dirty = false;
        return true;
    }

    /** Present every dirty frame immediately when the cap matches or exceeds panel refresh. */
    boolean takeImmediate() {
        if (!dirty) return false;
        dirty = false;
        cadence = 0;
        remainder = 0;
        return true;
    }
}
