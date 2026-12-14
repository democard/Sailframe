package dev.sailframe.remote.engine;

import static org.junit.Assert.assertEquals;

import java.nio.charset.StandardCharsets;
import org.junit.Test;

public final class PayloadsTest {
    @Test
    public void privacyScreenEncodesBooleanState() {
        assertEquals("{\"type\":\"privacy_screen\",\"enabled\":true}",
                new String(Payloads.privacyScreen(true), StandardCharsets.UTF_8));
        assertEquals("{\"type\":\"privacy_screen\",\"enabled\":false}",
                new String(Payloads.privacyScreen(false), StandardCharsets.UTF_8));
    }
}
