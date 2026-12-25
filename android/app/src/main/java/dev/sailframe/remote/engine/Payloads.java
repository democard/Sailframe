package dev.sailframe.remote.engine;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.nio.charset.StandardCharsets;

/** Outbound control frames. Link validates inputs and chooses the reliable stream. */
final class Payloads {
    private Payloads() {}

    static byte[] hello(String devicePublicKey) {
        // No local screens. Ask Windows to publish the active cursor, including custom themes.
        return encode(3, "host_info", () -> new JSONObject()
                .put("host_name", "Sailframe Android")
                .put("platform", "android")
                .put("display_num", 0)
                .put("displays", new JSONArray())
                .put("supports_video_codec_status", true)
                .put("supports_cursor_image", true)
                .put("supports_file_transfer", true)
                .put("device_trust", new JSONObject().put("version", 1)
                        .put("public_key", devicePublicKey)));
    }

    static String deviceTrustMessage(String hostId, String controllerId, String nonce,
                                     String publicKey) {
        if (hostId == null || !hostId.matches("[0-9]{9}") || controllerId == null ||
                !controllerId.matches("C-[0-9]{9}") || nonce == null || publicKey == null)
            throw new IllegalArgumentException("Invalid device challenge");
        return "Sailframe device trust v1\n" + hostId + "\n" + controllerId + "\n" +
                nonce + "\n" + publicKey;
    }

    static byte[] deviceTrustProof(String nonce, String publicKey, byte[] signature) {
        // Device-proof controls are dispatched by their versioned string type,
        // not by the legacy numeric type/field envelope used for input packets.
        try {
            return new JSONObject().put("type", "device_trust_proof")
                    .put("version", 1).put("nonce", nonce).put("public_key", publicKey)
                    .put("signature", java.util.Base64.getEncoder().encodeToString(signature))
                    .toString().getBytes(StandardCharsets.UTF_8);
        } catch (JSONException e) {
            throw new IllegalArgumentException("Invalid device trust proof", e);
        }
    }

    static byte[] video(int quality, int fps, int preference, long requestId, int captureFps) {
        return video(quality, fps, preference, requestId, captureFps, false);
    }

    static byte[] video(int quality, int fps, int preference, long requestId, int captureFps,
                        boolean ordered) {
        return encode(11, "video_settings", () -> new JSONObject()
                .put("quality", quality)
                .put("frame_rate", fps)
                .putOpt("capture_fps", captureFps > 0 ? captureFps : null)
                .put("preference", preference)
                .put("request_id", requestId)
                .putOpt("ordered", ordered ? Boolean.TRUE : null)
                .put("accepted", false));
    }

    static byte[] key(int vk, boolean down) {
        return encode(1, "keyboard", () -> new JSONObject()
                .put("key_value", vk)
                .put("scan_code", 0)
                .put("extended", false)
                .put("flag", down ? 0 : 1));
    }

    static byte[] pointer(float x, float y, int flag, int wheel) {
        // All fields are numeric. Keep x/y as floats, as read by the Windows peer;
        // JSONObject.put would promote them to doubles on every mouse sample.
        if (!Float.isFinite(x) || !Float.isFinite(y)) throw new IllegalArgumentException("Invalid position");
        String frame = "{\"type\":0,\"mouse\":{\"x\":" + x + ",\"y\":" + y
                + ",\"flag\":" + flag + ",\"s\":" + wheel + "}}";
        return frame.getBytes(StandardCharsets.UTF_8);
    }

    static byte[] text(String text) {
        return encode(13, "text", () -> text);
    }

    static byte[] privacyScreen(boolean enabled) {
        return ("{\"type\":\"privacy_screen\",\"enabled\":" + enabled + "}")
                .getBytes(StandardCharsets.UTF_8);
    }

    static byte[] audioControl(boolean audioEnabled, boolean hostMuted) {
        return ("{\"type\":\"audio_control\",\"audio_enabled\":" + audioEnabled
                + ",\"host_muted\":" + hostMuted + "}")
                .getBytes(StandardCharsets.UTF_8);
    }

    static byte[] powerControl(String action) {
        if (!"lock".equals(action) && !"restart".equals(action) && !"shutdown".equals(action)) {
            throw new IllegalArgumentException("Invalid power action: " + action);
        }
        return ("{\"type\":\"power_control\",\"action\":\"" + action + "\"}")
                .getBytes(StandardCharsets.UTF_8);
    }

    private interface Body {
        Object value() throws JSONException;
    }

    private static byte[] encode(int type, String field, Body body) {
        try {
            return new JSONObject().put("type", type).put(field, body.value())
                    .toString().getBytes(StandardCharsets.UTF_8);
        } catch (JSONException e) {
            throw new IllegalArgumentException("Invalid payload for " + field, e);
        }
    }
}
