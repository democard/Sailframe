package dev.sailframe.remote;

/** MiniRTC video adaptation preferences, ordered as shown in the settings panel. */
public final class VideoPreference {
    public static final int MAINTAIN_FRAME_RATE = 0;
    public static final int MAINTAIN_RESOLUTION = 1;
    public static final int BALANCED = 2;
    public static final int DEFAULT = BALANCED;

    private VideoPreference() {}

    public static boolean isValid(int value) {
        return value == MAINTAIN_FRAME_RATE || value == MAINTAIN_RESOLUTION || value == BALANCED;
    }

    public static int normalize(int value) {
        return isValid(value) ? value : DEFAULT;
    }

    public static int valueAt(int position) {
        return switch (position) {
            case 0 -> MAINTAIN_FRAME_RATE;
            case 1 -> BALANCED;
            case 2 -> MAINTAIN_RESOLUTION;
            default -> throw new IllegalArgumentException("Invalid video preference position");
        };
    }

    public static int positionOf(int value) {
        return switch (normalize(value)) {
            case MAINTAIN_FRAME_RATE -> 0;
            case BALANCED -> 1;
            case MAINTAIN_RESOLUTION -> 2;
            default -> throw new AssertionError("Normalized preference is invalid");
        };
    }
}
