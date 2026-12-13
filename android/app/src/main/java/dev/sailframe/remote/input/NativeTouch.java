package dev.sailframe.remote.input;

import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import java.util.BitSet;

/** Direct touch on the fitted Display1 view. Windows interprets taps, holds and gestures. */
final class NativeTouch {
    private static final int DOWN = 0, MOVE = 1, UP = 2, CANCEL = 3;
    private static final int MAX_CONTACTS = 10;

    private final Controls.Sink sink;
    private final BitSet active = new BitSet(32);

    NativeTouch(Controls.Sink sink) {
        this.sink = sink;
    }

    void cancel() {
        if (active.isEmpty()) return;
        active.clear();
        sink.touch(TouchFrame.CANCEL);
    }

    boolean handle(View view, MotionEvent event, boolean canceled) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) cancel();
        if (active.isEmpty()) {
            if (!finger(event, 0)) return false;
            // A stroke interrupted by a release cannot resume halfway.
            if (action != MotionEvent.ACTION_DOWN) return true;
            view.requestUnbufferedDispatch(event);
        }

        int phase = switch (action) {
            case MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> DOWN;
            case MotionEvent.ACTION_MOVE -> MOVE;
            case MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> canceled ? CANCEL : UP;
            default -> -1;
        };
        if (phase == -1) return false;

        // Edges affect only the changed ID. The host retains stationary contacts between frames.
        int first = phase == MOVE ? 0 : event.getActionIndex();
        int end = phase == MOVE ? event.getPointerCount() : first + 1;
        StringBuilder frame = new StringBuilder(TouchFrame.HEADER);
        for (int i = first; i < end; i++) {
            int id = event.getPointerId(i);
            if (id < 0 || id > 31) continue;
            float x = event.getX(i) / view.getWidth();
            float y = event.getY(i) / view.getHeight();
            if (!Float.isFinite(x) || !Float.isFinite(y)) {
                cancel();
                return true;
            }
            if (phase == DOWN) {
                if (!finger(event, i) || active.get(id) || active.cardinality() >= MAX_CONTACTS
                        || x < 0 || x > 1 || y < 0 || y > 1) continue;
                active.set(id);
            } else {
                if (!active.get(id)) continue;
                if (phase != MOVE) active.clear(id);
            }
            if (frame.length() > TouchFrame.HEADER.length()) frame.append(',');
            frame.append('[').append(id).append(',').append(phase).append(',')
                    .append(clamp(x)).append(',').append(clamp(y)).append(']');
        }
        if (frame.length() > TouchFrame.HEADER.length())
            sink.touch(new TouchFrame(frame, !active.isEmpty(), phase == MOVE));
        if (action == MotionEvent.ACTION_UP) cancel();
        return true;
    }

    private static boolean finger(MotionEvent event, int index) {
        int tool = event.getToolType(index);
        return tool == MotionEvent.TOOL_TYPE_FINGER
                || (tool == MotionEvent.TOOL_TYPE_UNKNOWN && event.isFromSource(InputDevice.SOURCE_TOUCHSCREEN));
    }

    private static float clamp(float value) {
        return Math.max(0f, Math.min(1f, value));
    }
}
