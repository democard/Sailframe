package dev.sailframe.remote.video;

/** Select a display refresh rate without changing the requested stream cadence. */
final class RefreshMode {
    private RefreshMode() {}

    // Include the 1000/1001 family (59.94, 119.88, …) and small reporting errors.
    private static final double RELATIVE_TOLERANCE = 0.0015;

    /** Rates must be from modes with the current display dimensions. Zero means no vote. */
    static float choose(int fps, float... rates) {
        if (fps <= 0 || rates == null) return 0;
        float highest = 0, best = 0;
        double bestMultiple = Double.POSITIVE_INFINITY, bestError = Double.POSITIVE_INFINITY;
        for (float rate : rates) {
            if (!Float.isFinite(rate) || rate <= 0) continue;
            highest = Math.max(highest, rate);
            double multiple = Math.rint((double) rate / fps);
            if (multiple < 1) continue;
            double nominal = multiple * fps;
            double error = Math.abs(rate - nominal);
            if (error > nominal * RELATIVE_TOLERANCE) continue;
            // Prefer the lowest whole cadence, then the most accurate rate in that mode.
            if (multiple < bestMultiple || (multiple == bestMultiple && error < bestError)) {
                bestMultiple = multiple;
                bestError = error;
                best = rate;
            }
        }
        // Non-integral cadences: a shorter display interval reduces presentation jitter.
        return best > 0 ? best : highest;
    }
}
