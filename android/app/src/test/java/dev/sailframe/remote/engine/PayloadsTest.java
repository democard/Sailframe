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

    @Test
    public void audioControlEncodesEnabledAndMuteFlags() {
        assertEquals("{\"type\":\"audio_control\",\"audio_enabled\":true,\"host_muted\":false}",
                new String(Payloads.audioControl(true, false), StandardCharsets.UTF_8));
        assertEquals("{\"type\":\"audio_control\",\"audio_enabled\":true,\"host_muted\":true}",
                new String(Payloads.audioControl(true, true), StandardCharsets.UTF_8));
        assertEquals("{\"type\":\"audio_control\",\"audio_enabled\":false,\"host_muted\":true}",
                new String(Payloads.audioControl(false, true), StandardCharsets.UTF_8));
    }
}
