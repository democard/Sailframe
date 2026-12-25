package dev.sailframe.remote;

import android.content.Context;
import android.graphics.*;
import android.graphics.drawable.Drawable;
import android.view.View;

/**
 * Moon Tide arched portal backdrop & lunar crest emblem derived directly from the
 * Sailframe Moon Tide ("月潮 · 泊浪") SVG geometry.
 */
final class MoonPortalDrawable extends Drawable {
    private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint glowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint rimPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint echoPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint rosePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint dashPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint glintPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint wavePaint = new Paint(Paint.ANTI_ALIAS_FLAG);

    private final Path portal = new Path();
    private final Path echo = new Path();
    private final Path echoLeft = new Path();
    private final Path echoRight = new Path();
    private final Path innerDash = new Path();
    private final Path bottomWave = new Path();
    private final Path sparkLeft = new Path();
    private final Path sparkRight = new Path();

    private float w, h, leftDotX, leftDotY, rightDotX, rightDotY, dotRadius;

    MoonPortalDrawable(Ui ui) {
        rimPaint.setStyle(Paint.Style.STROKE);
        rimPaint.setStrokeWidth(ui.dp(1.25f));
        echoPaint.setStyle(Paint.Style.STROKE);
        echoPaint.setStrokeWidth(ui.dp(0.95f));
        rosePaint.setStyle(Paint.Style.STROKE);
        rosePaint.setStrokeWidth(ui.dp(0.95f));
        rosePaint.setColor(0x4ac38d94);

        dashPaint.setStyle(Paint.Style.STROKE);
        dashPaint.setStrokeWidth(ui.dp(1.0f));
        dashPaint.setColor(0x80ffcf93);
        dashPaint.setPathEffect(new DashPathEffect(new float[] {ui.dp(1.5f), ui.dp(6.5f)}, 0f));

        glintPaint.setColor(0xffffce9b);
        wavePaint.setStyle(Paint.Style.STROKE);
        wavePaint.setStrokeWidth(ui.dp(1.0f));
        dotRadius = ui.dp(1.6f);
    }

    @Override
    protected void onBoundsChange(Rect bounds) {
        super.onBoundsChange(bounds);
        w = bounds.width();
        h = bounds.height();
        if (w <= 0 || h <= 0) return;

        portal.reset();
        portal.moveTo(sx(9f), sy(536f));
        portal.lineTo(sx(9f), sy(214f));
        portal.cubicTo(sx(9f), sy(96f), sx(109f), sy(13f), sx(230f), sy(13f));
        portal.cubicTo(sx(351f), sy(13f), sx(451f), sy(96f), sx(451f), sy(214f));
        portal.lineTo(sx(451f), sy(536f));
        portal.quadTo(sx(451f), sy(574f), sx(418f), sy(580f));
        portal.cubicTo(sx(364f), sy(590f), sx(337f), sy(566f), sx(286f), sy(583f));
        portal.cubicTo(sx(257f), sy(593f), sx(245f), sy(603f), sx(211f), sy(603f));
        portal.cubicTo(sx(159f), sy(604f), sx(146f), sy(577f), sx(95f), sy(584f));
        portal.quadTo(sx(9f), sy(598f), sx(9f), sy(536f));
        portal.close();

        echo.reset();
        echo.moveTo(sx(1f), sy(343f));
        echo.lineTo(sx(1f), sy(219f));
        echo.cubicTo(sx(1f), sy(89f), sx(100f), sy(2f), sx(230f), sy(2f));
        echo.cubicTo(sx(360f), sy(2f), sx(459f), sy(94f), sx(459f), sy(221f));
        echo.lineTo(sx(459f), sy(300f));

        echoLeft.reset();
        echoLeft.moveTo(sx(2f), sy(238f));
        echoLeft.cubicTo(sx(0f), sy(118f), sx(80f), sy(14f), sx(209f), sy(2f));

        echoRight.reset();
        echoRight.moveTo(sx(458f), sy(237f));
        echoRight.quadTo(sx(460f), sy(135f), sx(406f), sy(68f));

        innerDash.reset();
        innerDash.moveTo(sx(22f), sy(248f));
        innerDash.cubicTo(sx(21f), sy(118f), sx(112f), sy(24f), sx(230f), sy(24f));
        innerDash.cubicTo(sx(349f), sy(24f), sx(437f), sy(116f), sx(438f), sy(240f));

        bottomWave.reset();
        bottomWave.moveTo(sx(65f), sy(587f));
        bottomWave.cubicTo(sx(158f), sy(568f), sx(165f), sy(613f), sx(218f), sy(613f));
        bottomWave.cubicTo(sx(291f), sy(613f), sx(291f), sy(559f), sx(397f), sy(593f));

        buildSpark(sparkLeft, sx(8f), sy(283f), sx(14f) - sx(8f), sy(306f) - sy(283f));
        buildSpark(sparkRight, sx(451f), sy(360f), sx(457f) - sx(451f), sy(380f) - sy(360f));
        leftDotX = sx(9f);
        leftDotY = sy(321f);
        rightDotX = sx(451f);
        rightDotY = sy(328f);

        fillPaint.setShader(new LinearGradient(0f, 0f, w * 0.34f, h,
                new int[] {0x6c302343, 0xd4302543, 0xf2201f3e},
                new float[] {0f, 0.54f, 1f}, Shader.TileMode.CLAMP));

        glowPaint.setShader(new RadialGradient(sx(230f), sy(210f), Math.max(1f, w * 0.54f),
                new int[] {0x38db957c, 0x00c38d94}, new float[] {0f, 1f}, Shader.TileMode.CLAMP));

        Shader rimShader = new LinearGradient(0f, 0f, w * 0.25f, h,
                new int[] {0xfff4bb77, 0x80f7bc8e, 0x5cd8a7ae, 0x99efd1a7},
                new float[] {0f, 0.34f, 0.78f, 1f}, Shader.TileMode.CLAMP);
        rimPaint.setShader(rimShader);
        echoPaint.setShader(rimShader);
        wavePaint.setShader(rimShader);
    }

    private float sx(float u) {
        return u * (w / 460f);
    }

    private float sy(float v) {
        return v * (h / 620f);
    }

    private static void buildSpark(Path path, float cx, float cy, float rx, float ry) {
        path.reset();
        path.moveTo(cx, cy - ry);
        path.quadTo(cx + rx * 0.18f, cy - ry * 0.14f, cx + rx, cy);
        path.quadTo(cx + rx * 0.18f, cy + ry * 0.14f, cx, cy + ry);
        path.quadTo(cx - rx * 0.18f, cy + ry * 0.14f, cx - rx, cy);
        path.quadTo(cx - rx * 0.18f, cy - ry * 0.14f, cx, cy - ry);
        path.close();
    }

    @Override
    public void draw(Canvas canvas) {
        if (w <= 0 || h <= 0) return;
        canvas.drawPath(echoLeft, rosePaint);
        canvas.drawPath(echoRight, rosePaint);
        canvas.drawPath(echo, echoPaint);

        canvas.drawPath(portal, fillPaint);
        int saved = canvas.save();
        canvas.clipPath(portal);
        canvas.drawRect(0f, 0f, w, h * 0.70f, glowPaint);
        canvas.restoreToCount(saved);

        canvas.drawPath(innerDash, dashPaint);
        canvas.drawPath(portal, rimPaint);
        canvas.drawPath(sparkLeft, glintPaint);
        canvas.drawPath(sparkRight, glintPaint);
        canvas.drawCircle(leftDotX, leftDotY, dotRadius, glintPaint);
        canvas.drawCircle(rightDotX, rightDotY, dotRadius, glintPaint);
        canvas.drawPath(bottomWave, wavePaint);
    }

    @Override
    public void setAlpha(int alpha) {
        fillPaint.setAlpha(alpha);
        rimPaint.setAlpha(alpha);
    }

    @Override
    public void setColorFilter(ColorFilter filter) {
        fillPaint.setColorFilter(filter);
        rimPaint.setColorFilter(filter);
    }

    @Override
    public int getOpacity() {
        return PixelFormat.TRANSLUCENT;
    }

    /** Compact Lunar Crest vector header with animated orbiting planet. */
    static View lunarCrest(Context context) {
        return new LunarCrestView(context);
    }

    private static final class LunarCrestView extends View {
        private final Paint halo = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint orbit = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint ring = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint ray = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint darkDisc = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint crescent = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint glint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint planet = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path crescentPath = new Path();
        private final Path spark = new Path();
        private long startTimeMs;
        private boolean animating = true;

        LunarCrestView(Context context) {
            super(context);
            orbit.setStyle(Paint.Style.STROKE);
            orbit.setStrokeWidth(1.0f);
            ring.setStyle(Paint.Style.STROKE);
            ring.setStrokeWidth(0.9f);
            ring.setColor(0x98f3c894);
            ring.setPathEffect(new DashPathEffect(new float[] {1.4f, 4.5f}, 0f));
            ray.setStyle(Paint.Style.STROKE);
            ray.setStrokeWidth(0.9f);
            ray.setColor(0xabf3c894);
            darkDisc.setColor(0xff412e49);
            glint.setColor(0xffffdfab);
            planet.setColor(0xffe5a776);
            startTimeMs = System.currentTimeMillis();
        }

        @Override
        protected void onSizeChanged(int w, int h, int oldW, int oldH) {
            super.onSizeChanged(w, h, oldW, oldH);
            halo.setShader(new RadialGradient(140f, 67f, 65f,
                    new int[] {0x70ffd59b, 0x00e39770}, new float[] {0f, 1f}, Shader.TileMode.CLAMP));
            crescent.setShader(new LinearGradient(111f, 37f, 150f, 95f,
                    new int[] {0xffffefd2, 0xfff4c388, 0xffc88670},
                    new float[] {0f, 0.62f, 1f}, Shader.TileMode.CLAMP));
            crescentPath.reset();
            crescentPath.addArc(new RectF(111f, 37f, 169f, 95f), 270f, -270f);
            crescentPath.cubicTo(151f, 81f, 119f, 58f, 140f, 37f);
            crescentPath.close();
        }

        @Override
        protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            animating = true;
            postInvalidateOnAnimation();
        }

        @Override
        protected void onDetachedFromWindow() {
            animating = false;
            super.onDetachedFromWindow();
        }

        @Override
        protected void onDraw(Canvas canvas) {
            float vw = getWidth(), vh = getHeight();
            if (vw <= 0 || vh <= 0) return;
            float s = Math.min(vw / 280f, vh / 134f);
            float ox = (vw - 280f * s) / 2f;
            float oy = (vh - 134f * s) / 2f;

            int saved = canvas.save();
            canvas.translate(ox, oy);
            canvas.scale(s, s);

            canvas.drawCircle(140f, 67f, 65f, halo);

            canvas.save();
            canvas.rotate(-10f, 140f, 68f);
            orbit.setColor(0xd6f3c894);
            canvas.drawOval(new RectF(33f, 46f, 247f, 90f), orbit);
            canvas.restore();

            canvas.save();
            canvas.rotate(12f, 140f, 68f);
            orbit.setColor(0x6bf3c894);
            canvas.drawOval(new RectF(48f, 48f, 232f, 88f), orbit);
            canvas.restore();

            canvas.drawCircle(140f, 66f, 40f, ring);
            canvas.drawLine(140f, 0f, 140f, 25f, ray);
            canvas.drawLine(140f, 109f, 140f, 128f, ray);
            canvas.drawLine(37f, 86f, 6f, 92f, ray);
            canvas.drawLine(244f, 50f, 273f, 45f, ray);

            canvas.drawCircle(140f, 66f, 29f, darkDisc);
            orbit.setColor(0xfff6cd91);
            canvas.drawCircle(140f, 66f, 29f, orbit);
            canvas.drawPath(crescentPath, crescent);

            drawSpark(canvas, 149f, 54f, 0.68f);
            drawSpark(canvas, 140f, 16f, 0.63f);
            drawSpark(canvas, 140f, 120f, 0.48f);
            drawSpark(canvas, 50f, 56f, 0.64f);
            drawSpark(canvas, 230f, 81f, 0.66f);

            canvas.drawCircle(76f, 94f, 1.75f, glint);
            canvas.drawCircle(200f, 40f, 1.25f, glint);
            canvas.drawCircle(116f, 14f, 1.05f, glint);
            canvas.drawCircle(96f, 41f, 1.0f, glint);
            canvas.drawCircle(167f, 113f, 1.2f, glint);

            double elapsed = (System.currentTimeMillis() - startTimeMs) % 24000L;
            double theta = (elapsed / 24000.0) * 2.0 * Math.PI;
            float lx = (float) (107.0 * Math.cos(theta));
            float ly = (float) (22.0 * Math.sin(theta));
            double rad = Math.toRadians(-10.0);
            float px = 140f + (float) (lx * Math.cos(rad) - ly * Math.sin(rad));
            float py = 68f + (float) (lx * Math.sin(rad) + ly * Math.cos(rad));
            canvas.drawCircle(px, py, 3.8f, planet);

            canvas.restoreToCount(saved);
            if (animating && isShown()) postInvalidateOnAnimation();
        }

        private void drawSpark(Canvas canvas, float cx, float cy, float scale) {
            buildSpark(spark, cx, cy, 6f * scale, 11f * scale);
            canvas.drawPath(spark, glint);
        }
    }
}
