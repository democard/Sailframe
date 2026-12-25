package dev.sailframe.remote.engine;

import dev.sailframe.remote.FrameLimit;
import java.util.concurrent.atomic.AtomicLong;

/** One video setting in flight. Selection happens on the caller, replies and timers on RTC. */
final class VideoRequests {
    static final long RETRY_MS = 3000, TIMEOUT_MS = 6000;
    enum Reply { IGNORE, ACCEPTED, REJECTED }

    private final AtomicLong selection = new AtomicLong();
    private volatile Request latest;
    private Request pending;
    private long sequence;

    long select() {
        return selection.incrementAndGet();
    }

    boolean selected(long revision) {
        return revision == selection.get();
    }

    Request begin(long revision, int quality, int fps, int preference, boolean exact,
                  boolean ordered, long now) {
        if (!selected(revision)) return null;
        sequence = sequence == 0xffff_ffffL ? 1 : sequence + 1;
        latest = pending = new Request(revision, sequence, quality, fps, preference, exact, ordered, now);
        return pending;
    }

    // Check again on main: the next selection may have overtaken a queued UI callback.
    boolean current(Request request) {
        return request != null && request == latest && selected(request.revision);
    }

    Request waiting() {
        return current(pending) ? pending : null;
    }

    boolean takeRetry(Request request, long now) {
        if (request != waiting() || request == null || !request.ordered || request.retried
                || now - request.started < RETRY_MS || request.expired(now)) return false;
        request.retried = true;
        return true;
    }

    boolean finish(Request request) {
        if (request == null || request != waiting()) return false;
        pending = null;
        return true;
    }

    static final class Request {
        final long revision, id, started;
        final int quality, rate, preference, capture;
        final boolean ordered;
        private boolean retried;

        private Request(long revision, long id, int quality, int fps, int preference,
                        boolean exact, boolean ordered, long started) {
            this.revision = revision;
            this.id = id;
            this.quality = quality;
            this.rate = FrameLimit.request(fps);
            this.preference = preference;
            this.capture = exact ? fps : 0;
            this.ordered = ordered;
            this.started = started;
        }

        int reportedFps() {
            return capture > 0 ? capture : rate;
        }

        boolean expired(long now) {
            return now - started >= TIMEOUT_MS;
        }

        Reply reply(Object requestId, Object accepted, Object quality, Object rate,
                    Object capture, Object preference) {
            if (!matches(requestId, id) || !(accepted instanceof Boolean applied)) return Reply.IGNORE;
            // The host rejects conflicting same-ID packets by echoing their own settings.
            // Legacy rejections may contain only the ID; check every field that is present.
            boolean requireSettings = ordered || applied;
            if ((requireSettings || quality != null) && !matches(quality, this.quality)) return Reply.IGNORE;
            if ((requireSettings || rate != null) && !matches(rate, this.rate)) return Reply.IGNORE;
            if ((ordered || preference != null) && !matches(preference, this.preference))
                return Reply.IGNORE;
            if (ordered || this.capture > 0) {
                if ((requireSettings || capture != null) && !matches(capture, reportedFps()))
                    return Reply.IGNORE;
            } else if (capture != null && !matches(capture, 0) && !matches(capture, this.rate)) {
                return Reply.IGNORE;
            }
            return applied ? Reply.ACCEPTED : Reply.REJECTED;
        }

        private static boolean matches(Object value, long expected) {
            // JSONObject.optInt/optLong truncate fractional values, including request IDs.
            return value instanceof Number n && n.doubleValue() == expected;
        }
    }
}
