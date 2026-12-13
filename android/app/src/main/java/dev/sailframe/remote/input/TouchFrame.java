package dev.sailframe.remote.input;

import java.nio.charset.StandardCharsets;

/** Encoded on the input thread. The RTC thread tracks whether teardown still owes a cancel. */
public final class TouchFrame {
    static final String HEADER = "{\"type\":17,\"display\":0,\"contacts\":[";
    public static final TouchFrame CANCEL = new TouchFrame(new StringBuilder(HEADER), false);

    public final byte[] bytes;
    public final boolean contactsRemain;
    public final boolean coalescable;

    TouchFrame(StringBuilder frame, boolean contactsRemain) {
        this(frame, contactsRemain, false);
    }

    TouchFrame(StringBuilder frame, boolean contactsRemain, boolean coalescable) {
        bytes = frame.append("]}").toString().getBytes(StandardCharsets.UTF_8);
        this.contactsRemain = contactsRemain;
        this.coalescable = coalescable;
    }
}
