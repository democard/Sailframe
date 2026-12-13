package dev.sailframe.remote.engine;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;

import org.json.JSONObject;

import java.nio.ByteBuffer;
import java.util.Base64;

/** One host-supplied cursor, in original pixels, decoded off the UI thread. */
public final class CursorImage {
    private static final int TYPE = 20, MAX_EDGE = 256, MAX_BASE64 = 64 * 1024;
    private static final String MAX_ID = "18446744073709551615";

    public final String id;
    public final Bitmap bitmap;
    public final int hotX, hotY;
    public final float scale;

    private CursorImage(String id, Bitmap bitmap, int hotX, int hotY, float scale) {
        this.id = id;
        this.bitmap = bitmap;
        this.hotX = Math.max(0, Math.min(hotX, bitmap.getWidth()));
        this.hotY = Math.max(0, Math.min(hotY, bitmap.getHeight()));
        this.scale = scale;
    }

    // Keep the full unsigned 64-bit ID. A JSON double may already have lost precision.
    static String imageId(JSONObject event) {
        Object value = event.opt("image_id");
        if (value instanceof Integer || value instanceof Long)
            return ((Number) value).longValue() > 0 ? value.toString() : "";
        if (!(value instanceof String text)) return "";
        int start = 0;
        while (start < text.length() && text.charAt(start) == '0') start++;
        String id = text.substring(start);
        if (id.length() > MAX_ID.length()
                || (id.length() == MAX_ID.length() && id.compareTo(MAX_ID) > 0)) return "";
        for (int i = 0; i < id.length(); i++)
            if (id.charAt(i) < '0' || id.charAt(i) > '9') return "";
        return id;
    }

    public static CursorImage decode(JSONObject event) {
        if (event == null || !Integer.valueOf(TYPE).equals(event.opt("type"))
                || !"png".equals(event.opt("encoding"))) return null;
        String id = imageId(event);
        if (id.isEmpty() || !(event.opt("width") instanceof Integer width)
                || !(event.opt("height") instanceof Integer height)
                || width < 1 || width > MAX_EDGE || height < 1 || height > MAX_EDGE
                || !(event.opt("hotspot_x") instanceof Integer x)
                || !(event.opt("hotspot_y") instanceof Integer y)) return null;
        Object factor = event.opt("scale_factor");
        if (factor != null && !(factor instanceof Number)) return null;
        float scale = factor == null ? 1f : ((Number) factor).floatValue();
        if (!Float.isFinite(scale) || scale <= 0) return null;
        if (!(event.opt("data") instanceof String data) || data.isEmpty()
                || data.length() > MAX_BASE64 || data.length() % 4 != 0) return null;

        try {
            byte[] png = Base64.getDecoder().decode(data);
            if (!boundedPng(png, width, height)) return null;
            Bitmap bitmap = BitmapFactory.decodeByteArray(png, 0, png.length);
            if (bitmap == null || bitmap.getWidth() != width || bitmap.getHeight() != height) return null;
            bitmap.setDensity(Bitmap.DENSITY_NONE);
            return new CursorImage(id, bitmap, x, y, scale);
        } catch (IllegalArgumentException invalid) {
            return null;
        }
    }

    // Check the actual IHDR before allocating pixels. BitmapFactory handles decoding,
    // but accepts some truncated files, so also require the closing IEND chunk.
    private static boolean boundedPng(byte[] png, int width, int height) {
        if (png.length < 45) return false;
        ByteBuffer data = ByteBuffer.wrap(png);
        return data.getLong() == 0x89504e470d0a1a0aL
                && data.getInt() == 13 && data.getInt() == 0x49484452
                && data.getInt() == width && data.getInt() == height
                && data.getInt(png.length - 12) == 0
                && data.getLong(png.length - 8) == 0x49454e44ae426082L;
    }
}
