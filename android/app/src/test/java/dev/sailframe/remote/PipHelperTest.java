package dev.sailframe.remote;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public final class PipHelperTest {
    @Test
    public void keepsNormalAspectRatios() {
        assertArrayEquals(new int[] {1920, 1080}, PipHelper.clampedAspect(1920, 1080));
        assertArrayEquals(new int[] {2560, 1600}, PipHelper.clampedAspect(2560, 1600));
    }

    @Test
    public void fallsBackForInvalidSize() {
        assertArrayEquals(new int[] {16, 9}, PipHelper.clampedAspect(0, 0));
        assertArrayEquals(new int[] {16, 9}, PipHelper.clampedAspect(-1, 1080));
    }

    @Test
    public void clampsExtremeAspectRatios() {
        int[] wide = PipHelper.clampedAspect(3840, 1080);
        double wideRatio = (double) wide[0] / wide[1];
        assertTrue(wideRatio <= 2.381 && wideRatio >= 2.37);

        int[] tall = PipHelper.clampedAspect(500, 2000);
        double tallRatio = (double) tall[0] / tall[1];
        assertTrue(tallRatio >= 0.419 && tallRatio <= 0.43);
    }
}
