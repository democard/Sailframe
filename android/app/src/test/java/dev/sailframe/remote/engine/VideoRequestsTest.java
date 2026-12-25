package dev.sailframe.remote.engine;

import org.junit.Test;

import static dev.sailframe.remote.engine.VideoRequests.Reply.*;
import static org.junit.Assert.*;

public class VideoRequestsTest {
    private final VideoRequests requests = new VideoRequests();

    @Test public void legacyAckMayOmitOptionalFieldsButCannotChangeTierOrQuality() {
        var request = requests.begin(0, 2, 90, 1, false, false, 0);
        assertEquals(120, request.reportedFps());
        assertEquals(ACCEPTED, request.reply(1, true, 2, 120, null, null));
        assertEquals(ACCEPTED, request.reply(1, true, 2, 120, 120, 1));
        assertEquals(IGNORE, request.reply(1, true, 1, 120, null, null));
        assertEquals(IGNORE, request.reply(1, true, 2, 60, null, null));
        assertEquals(IGNORE, request.reply(1, true, 2, 120, null, 0));
        assertEquals(REJECTED, request.reply(1, false, null, null, null, null));
        assertEquals(IGNORE, request.reply(1, false, 1, null, null, null));
        assertEquals(IGNORE, request.reply(1, false, null, 60, null, null));
        assertEquals(IGNORE, request.reply(1, false, 2, 120, 90, 1));
        assertEquals(IGNORE, request.reply(1, false, 2, 120, null, 0));
        assertFalse(requests.takeRetry(request, 3000));
    }

    @Test public void exactCaptureAndEncoderTierMustBothMatch() {
        var request = requests.begin(0, 2, 90, 1, true, true, 0);
        assertEquals(90, request.reportedFps());
        assertEquals(ACCEPTED, request.reply(1L, true, 2, 120, 90, 1));
        assertEquals(IGNORE, request.reply(1L, true, 2, 120, 120, 1));
        assertEquals(IGNORE, request.reply(1L, true, 2, 120, null, 1));
        assertEquals(IGNORE, request.reply(1L, true, 2, 120, 90, null));
        assertEquals(IGNORE, request.reply(1L, true, 2, 120, 90, 0));
        assertEquals(IGNORE, request.reply(1.25, true, 2, 120, 90, 1));
        assertEquals(IGNORE, request.reply(1, true, 2, 120.5, 90, 1));
        assertEquals(IGNORE, request.reply(1, null, 2, 120, 90, 1));
    }

    @Test public void selectionInvalidatesOutstandingReplyAndQueuedUiImmediately() {
        var old = requests.begin(0, 1, 60, 1, true, true, 0);
        var skipped = requests.select();
        var latest = requests.select();
        assertNull(requests.waiting());
        assertFalse(requests.takeRetry(old, 3000));
        assertNull(requests.begin(skipped, 0, 30, 1, true, true, 5));
        var next = requests.begin(latest, 2, 144, 0, true, true, 10);
        assertEquals(2L, next.id);
        assertEquals(IGNORE, next.reply(old.id, true, 2, 144, 144, 0));
        assertFalse(requests.finish(old));
        assertSame(next, requests.waiting());
        assertTrue(requests.finish(next));
        assertFalse(requests.finish(next));
        assertTrue(requests.current(next));
        requests.select();
        assertFalse(requests.current(next));
    }

    @Test public void orderedRetryIsSingleAndDoesNotExtendOriginalDeadline() {
        var request = requests.begin(0, 2, 144, 0, true, true, 250);
        assertFalse(requests.takeRetry(request, 3249));
        assertTrue(requests.takeRetry(request, 3250));
        assertFalse(requests.takeRetry(request, 4000));
        assertFalse(request.expired(6249));
        assertTrue(request.expired(6250));
        assertTrue(requests.finish(request));
        assertNull(requests.waiting());
        var delayed = requests.begin(0, 2, 144, 0, true, true, 7000);
        assertFalse(requests.takeRetry(delayed, 13000));
    }

    @Test public void negativeReplyAndCapabilityChangesSupersedeTheRightRequest() {
        var old = requests.begin(0, 2, 144, 0, false, false, 0);
        var next = requests.begin(0, 2, 144, 0, true, true, 30);
        assertFalse(requests.current(old));
        assertEquals(IGNORE, next.reply(old.id, false, null, null, null, null));
        assertEquals(IGNORE, next.reply(next.id, false, null, null, null, null));
        assertEquals(IGNORE, next.reply(next.id, false, 1, 144, 144, 0));
        assertEquals(IGNORE, next.reply(next.id, false, 2, 120, 144, 0));
        assertEquals(IGNORE, next.reply(next.id, false, 2, 144, 120, 0));
        assertEquals(IGNORE, next.reply(next.id, false, 2, 144, 144, 1));
        assertSame(next, requests.waiting());
        assertEquals(REJECTED, next.reply(next.id, false, 2, 144, 144, 0));
        assertTrue(requests.finish(next));
        assertFalse(requests.takeRetry(next, 3030));
    }
}
