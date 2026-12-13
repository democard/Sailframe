package dev.sailframe.remote;

/** MiniRTC still needs a compatible encoder tier even for hosts with exact capture rates. */
public final class FrameLimit {
    static final int[] PRESETS = {30, 60, 120, 144};

    static int read(CharSequence value) {
        if (value.length() < 1 || value.length() > 3) return 0;
        int n = 0;
        for (int i = 0; i < value.length(); i++) {
            int digit = Character.digit(value.charAt(i), 10);
            if (digit < 0) return 0;
            n = n * 10 + digit;
        }
        return n <= 144 ? n : 0;
    }

    public static int request(int ceiling) {
        if (ceiling > 0) {
            for (int rate : PRESETS) {
                if (rate >= ceiling) return rate;
            }
        }
        throw new IllegalArgumentException("Unsupported display limit");
    }

    private FrameLimit() {}
}
