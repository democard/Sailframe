package dev.sailframe.remote.engine;

import org.junit.Test;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

public class ControllerAttemptTest {
    @Test public void replayedLoginsCannotRepeatControllerStartOrJoin() {
        Link.ControllerAttempt direct = new Link.ControllerAttempt();
        assertFalse(direct.requestJoin());
        assertTrue(direct.start());
        assertFalse(direct.start());
        assertTrue(direct.requestJoin());
        assertFalse(direct.start());
        assertFalse(direct.requestJoin());
    }

    @Test public void relayEngineGetsItsOwnJoinAfterDirectTimeout() {
        Link.ControllerAttempt direct = new Link.ControllerAttempt();
        assertTrue(direct.start());
        assertTrue(direct.requestJoin());
        Link.ControllerAttempt relay = new Link.ControllerAttempt();
        assertFalse(relay.requestJoin());
        assertTrue(relay.start());
        assertTrue(relay.requestJoin());
        assertFalse(relay.requestJoin());
    }
}
