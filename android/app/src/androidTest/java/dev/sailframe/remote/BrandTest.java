package dev.sailframe.remote;

import static org.junit.Assert.*;

import android.content.Context;
import android.graphics.*;
import android.graphics.drawable.Drawable;
import androidx.test.platform.app.InstrumentationRegistry;
import org.junit.Test;

public final class BrandTest {
    @Test
    public void applicationIconHasTransparentBackgroundAndGaps() {
        Context app = InstrumentationRegistry.getInstrumentation().getTargetContext();
        Drawable icon = app.getDrawable(app.getApplicationInfo().icon);
        Bitmap bitmap = Bitmap.createBitmap(128, 128, Bitmap.Config.ARGB_8888);
        icon.setBounds(0, 0, 128, 128);
        icon.draw(new Canvas(bitmap));

        for (int[] p : new int[][] {{0, 0}, {127, 127}, {64, 32}, {64, 90}, {13, 108}}) {
            assertEquals(0, Color.alpha(bitmap.getPixel(p[0], p[1])));
        }
        for (int[] p : new int[][] {{35, 33}, {50, 70}, {95, 60}, {70, 104}}) {
            assertEquals(255, Color.alpha(bitmap.getPixel(p[0], p[1])));
        }
        bitmap.recycle();
    }
}
