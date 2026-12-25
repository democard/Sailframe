package dev.sailframe.remote.engine;

import org.json.JSONException;
import org.json.JSONObject;
import org.junit.Test;
import dev.sailframe.remote.FrameLimit;
import dev.sailframe.remote.VideoPreference;

import java.nio.charset.StandardCharsets;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

public class PayloadsTest {
    private static JSONObject frame(int type, byte[] bytes) throws JSONException {
        JSONObject value = new JSONObject(new String(bytes, StandardCharsets.UTF_8));
        assertEquals(type, value.getInt("type"));
        return value;
    }

    @Test public void controllerReportsNoDisplaysAndVersionedDeviceIdentity() throws JSONException {
        String key = "A".repeat(86) + "==";
        JSONObject message = frame(3, Payloads.hello(key));
        JSONObject info = message.getJSONObject("host_info");
        assertEquals("Sailframe Android", info.getString("host_name"));
        assertEquals("android", info.getString("platform"));
        assertEquals(0, info.getInt("display_num"));
        assertEquals(0, info.getJSONArray("displays").length());
        assertTrue(info.getBoolean("supports_video_codec_status"));
        assertTrue(info.getBoolean("supports_cursor_image"));
        assertEquals(1, info.getJSONObject("device_trust").getInt("version"));
        assertEquals(key, info.getJSONObject("device_trust").getString("public_key"));
    }

    @Test public void deviceProofUsesVersionedTopLevelControlFields() throws JSONException {
        byte[] signature = {1, 2, 3};
        JSONObject proof = new JSONObject(new String(Payloads.deviceTrustProof("nonce", "key", signature),
                java.nio.charset.StandardCharsets.UTF_8));
        assertEquals("device_trust_proof", proof.getString("type"));
        assertEquals(1, proof.getInt("version"));
        assertEquals("nonce", proof.getString("nonce"));
        assertEquals("key", proof.getString("public_key"));
        assertArrayEquals(signature, java.util.Base64.getDecoder().decode(proof.getString("signature")));
    }

    @Test public void balancedRequestKeepsUnsignedIdAndCurrentQualityAndRate() throws JSONException {
        JSONObject settings = frame(11, Payloads.video(2, 144, VideoPreference.DEFAULT,
                0xffff_ffffL, 0))
                .getJSONObject("video_settings");
        assertEquals(2, settings.getInt("quality"));
        assertEquals(144, settings.getInt("frame_rate"));
        assertEquals(VideoPreference.BALANCED, settings.getInt("preference"));
        assertEquals(4_294_967_295L, settings.getLong("request_id"));
        assertFalse(settings.getBoolean("accepted"));
        assertFalse(settings.has("capture_fps"));
        assertFalse(settings.has("ordered"));
    }

    @Test public void orderedFlagIsOnlyIncludedWhenNegotiated() throws JSONException {
        JSONObject settings = frame(11, Payloads.video(2, 120, VideoPreference.DEFAULT,
                0xffff_ffffL, 90, true)).getJSONObject("video_settings");
        assertTrue(settings.getBoolean("ordered"));
        assertEquals(120, settings.getInt("frame_rate"));
        assertEquals(90, settings.getInt("capture_fps"));
        assertEquals(4_294_967_295L, settings.getLong("request_id"));
    }

    @Test public void everyAdaptationPreferenceIsSentWithoutChangingQualityOrRate() throws JSONException {
        for (int preference : new int[]{VideoPreference.MAINTAIN_FRAME_RATE,
                VideoPreference.BALANCED, VideoPreference.MAINTAIN_RESOLUTION}) {
            JSONObject settings = frame(11, Payloads.video(2, 144, preference, 7, 0))
                    .getJSONObject("video_settings");
            assertEquals(2, settings.getInt("quality"));
            assertEquals(144, settings.getInt("frame_rate"));
            assertEquals(preference, settings.getInt("preference"));
        }
    }

    @Test public void optionalCaptureRateKeepsTheCompatibleEncoderTier() throws JSONException {
        for (int cap = 1; cap <= 144; cap++) {
            int tier = FrameLimit.request(cap);
            JSONObject settings = frame(11, Payloads.video(2, tier, VideoPreference.DEFAULT, cap, cap))
                    .getJSONObject("video_settings");
            assertEquals(tier, settings.getInt("frame_rate"));
            assertEquals(cap, settings.getInt("capture_fps"));
            assertEquals(cap, settings.getInt("request_id"));
        }
    }

    @Test public void escapeUsesWindowsVirtualKeyDownAndUp() throws JSONException {
        for (boolean down : new boolean[]{true, false}) {
            JSONObject key = frame(1, Payloads.key(0x1b, down)).getJSONObject("keyboard");
            assertEquals(27, key.getInt("key_value"));
            assertEquals(0, key.getInt("scan_code"));
            assertFalse(key.getBoolean("extended"));
            assertEquals(down ? 0 : 1, key.getInt("flag"));
        }
    }

    @Test public void pointerCarriesAbsolutePositionAndSignedWheelSteps() throws JSONException {
        for (int flag = 0; flag <= 8; flag++) {
            int steps = flag == 7 ? -2 : flag == 8 ? 1 : 0;
            JSONObject mouse = frame(0, Payloads.pointer(.25f, .75f, flag, steps))
                    .getJSONObject("mouse");
            assertEquals(.25, mouse.getDouble("x"), 0);
            assertEquals(.75, mouse.getDouble("y"), 0);
            assertEquals(flag, mouse.getInt("flag"));
            assertEquals(steps, mouse.getInt("s"));
            assertFalse(mouse.has("wheel_delta"));
            assertFalse(mouse.optBoolean("relative"));
        }
    }

    @Test public void pointerCoordinatesRoundTripAsHostFloats() throws JSONException {
        for (int i = 0; i <= 2800; ++i) {
            float x = i / 2800f;
            float y = (i % 1751) / 1750f;
            JSONObject mouse = frame(0, Payloads.pointer(x, y, 0, 0)).getJSONObject("mouse");
            assertEquals(x, (float) mouse.getDouble("x"), 0f);
            assertEquals(y, (float) mouse.getDouble("y"), 0f);
        }
    }

    @Test public void textUsesUtf8AndEscapesControlCharacters() throws JSONException {
        String input = "中文 ⛵ \ud83d\ude80\n\"\\\t";
        JSONObject message = frame(13, Payloads.text(input));
        assertEquals(input, message.getString("text"));
    }
}
