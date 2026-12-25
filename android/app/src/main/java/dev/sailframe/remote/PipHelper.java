package dev.sailframe.remote;

import android.util.Rational;

/** Computes valid Picture-in-Picture aspect ratios safely inside Android bounds. */
final class PipHelper {
    private static final double MIN_RATIO = 0.42;
    private static final double MAX_RATIO = 2.38;

    private PipHelper() {}

    static int[] clampedAspect(int width, int height) {
        if (width <= 0 || height <= 0) return new int[] {16, 9};
        double ratio = (double) width / (double) height;
        if (ratio >= MIN_RATIO && ratio <= MAX_RATIO) {
            return new int[] {width, height};
        }
        double clamped = Math.max(MIN_RATIO, Math.min(MAX_RATIO, ratio));
        return new int[] {(int) Math.round(clamped * 1000.0), 1000};
    }

    static Rational aspectRatio(int width, int height) {
        int[] pair = clampedAspect(width, height);
        return new Rational(pair[0], pair[1]);
    }
}
