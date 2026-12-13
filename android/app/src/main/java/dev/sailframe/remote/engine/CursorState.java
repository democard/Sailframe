package dev.sailframe.remote.engine;

import org.json.JSONObject;

/** The image, shape and position can change independently on the mouse stream. */
public final class CursorState {
    public enum Mode { REMOTE, WHILE_POINTING, NO_HOST_MOUSE, HIDDEN, UNCHANGED }

    public final Mode mode;
    public final String imageId;
    public final int shape;
    public final float x, y;
    private final int sequence;
    private final boolean sequenced;

    public CursorState(JSONObject state) {
        int render = state.optInt("render_mode");
        int reason = state.optInt("hidden_reason");
        shape = state.optInt("shape");
        imageId = CursorImage.imageId(state);
        sequence = state.optInt("seq");
        sequenced = state.has("seq") && (render != 0 || sequence != 0);
        mode = switch (render) {
            case 2 -> Mode.HIDDEN; // Already embedded in the video.
            case 3 -> switch (reason) {
                case 2 -> Mode.WHILE_POINTING; // Touch suppresses the host cursor.
                case 3 -> Mode.NO_HOST_MOUSE; // No physical mouse on the host.
                default -> Mode.HIDDEN;
            };
            case 4 -> Mode.UNCHANGED;
            default -> state.optBoolean("visible", true) && shape != 1 ? Mode.REMOTE : Mode.HIDDEN;
        };
        boolean position = state.optBoolean("position_update", true) && state.optBoolean("position_valid");
        x = position ? (float) state.optDouble("x") : Float.NaN;
        y = position ? (float) state.optDouble("y") : Float.NaN;
    }

    boolean follows(CursorState previous) {
        // The unsigned 32-bit sequence wraps; older hosts omit it or keep it at zero.
        return previous == null || (!sequenced && !previous.sequenced) || sequence - previous.sequence > 0;
    }
}
