package dev.sailframe.remote.engine;

import static org.junit.Assert.*;

import android.graphics.Bitmap;

import java.io.ByteArrayOutputStream;
import java.util.Base64;

import org.json.JSONObject;
import org.junit.Test;

public class CursorImageTest {
    private static final String MAX_ID = "18446744073709551615";

    public static JSONObject sample() throws Exception {
        int[] colors = {0xffd01a27, 0, 0x8000ff00, 0xff1155dd};
        Bitmap source = Bitmap.createBitmap(colors, 2, 2, Bitmap.Config.ARGB_8888);
        ByteArrayOutputStream png = new ByteArrayOutputStream();
        assertTrue(source.compress(Bitmap.CompressFormat.PNG, 100, png));
        return new JSONObject().put("type", 20).put("encoding", "png")
                .put("image_id", MAX_ID).put("width", 2).put("height", 2)
                .put("hotspot_x", 1).put("hotspot_y", 2).put("scale_factor", 1.5)
                .put("data", Base64.getEncoder().encodeToString(png.toByteArray()));
    }

    @Test public void preservesHostPixelsAlphaScaleAndTrailingEdgeHotspot() throws Exception {
        CursorImage image = CursorImage.decode(new JSONObject(sample().toString()));
        assertNotNull(image);
        assertEquals(MAX_ID, image.id);
        assertEquals(1.5f, image.scale, 0f);
        assertEquals(1, image.hotX);
        assertEquals(2, image.hotY);
        assertEquals(0xffd01a27, image.bitmap.getPixel(0, 0));
        assertEquals(0, image.bitmap.getPixel(1, 0));
        assertEquals(0x8000ff00, image.bitmap.getPixel(0, 1));
        assertEquals(0xff1155dd, image.bitmap.getPixel(1, 1));
    }

    @Test public void clampsLegacyHotspotsAndDefaultsToUnitScale() throws Exception {
        JSONObject event = sample().put("hotspot_x", -1).put("hotspot_y", 5);
        event.remove("scale_factor");
        CursorImage image = CursorImage.decode(event);
        assertNotNull(image);
        assertEquals(0, image.hotX);
        assertEquals(2, image.hotY);
        assertEquals(1f, image.scale, 0f);
    }

    @Test public void neverRoundsUnsignedIds() throws Exception {
        JSONObject state = new JSONObject();
        assertEquals("", CursorImage.imageId(state));
        assertEquals("42", CursorImage.imageId(state.put("image_id", 42)));
        assertEquals("42", CursorImage.imageId(state.put("image_id", "00042")));
        assertEquals(MAX_ID, CursorImage.imageId(state.put("image_id", MAX_ID)));
        for (Object value : new Object[] {0, -1, 1.0, "00", "+1", " 1", "1e3", "18446744073709551616"})
            assertEquals("", CursorImage.imageId(state.put("image_id", value)));
    }

    @Test public void ignoresStaleStatesAndAllowsSequenceWrapAndLegacyHosts() throws Exception {
        JSONObject data = new JSONObject().put("render_mode", 1).put("image_id", MAX_ID);
        CursorState old = new CursorState(data.put("seq", 0xffff_ffffL));
        assertEquals(MAX_ID, old.imageId);
        CursorState current = new CursorState(data.put("seq", 0));
        assertTrue(current.follows(old));
        assertFalse(old.follows(current));
        assertFalse(current.follows(current));
        CursorState legacy = new CursorState(data.put("render_mode", 0));
        assertTrue(legacy.follows(legacy));
    }

    @Test public void rejectsWrongProtocolAndInvalidMetadata() throws Exception {
        for (Object[] pair : new Object[][] {{"type", 8}, {"encoding", "gif"}, {"image_id", "0"},
                {"width", 3}, {"width", 257}, {"height", 0}, {"hotspot_x", 1.1},
                {"hotspot_y", "1"}, {"scale_factor", 0}, {"scale_factor", Double.MAX_VALUE},
                {"data", "AA=="}, {"data", "!!!!"}, {"data", new String(new char[65540])}}) {
            assertNull((String) pair[0], CursorImage.decode(sample().put((String) pair[0], pair[1])));
        }
    }

    @Test public void rejectsTruncatedAndOversizedPngBeforeDrawing() throws Exception {
        JSONObject event = sample();
        byte[] bytes = Base64.getDecoder().decode(event.getString("data"));
        byte[] truncated = java.util.Arrays.copyOf(bytes, bytes.length - 12);
        assertNull(CursorImage.decode(event.put("data", Base64.getEncoder().encodeToString(truncated))));
        bytes[16] = 0x7f; // Bogus IHDR width despite the small envelope.
        assertNull(CursorImage.decode(event.put("data", Base64.getEncoder().encodeToString(bytes))));
    }
}
