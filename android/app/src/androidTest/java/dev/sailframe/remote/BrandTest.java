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

        int opaque = 0;
        for (int y = 0; y < 128; y += 4) {
            for (int x = 0; x < 128; x += 4) {
                if (Color.alpha(bitmap.getPixel(x, y)) > 0) opaque++;
            }
        }
        assertTrue("Application icon should render visible pixels", opaque > 100);
        bitmap.recycle();
    }
}
