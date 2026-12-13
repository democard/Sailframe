package dev.sailframe.remote;

import org.junit.Test;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

public class VideoPreferenceTest {
    @Test public void balancedIsDefaultAndOptionsMapToProtocolValues() {
        assertEquals(VideoPreference.BALANCED, VideoPreference.DEFAULT);
        assertEquals(VideoPreference.MAINTAIN_FRAME_RATE, VideoPreference.valueAt(0));
        assertEquals(VideoPreference.BALANCED, VideoPreference.valueAt(1));
        assertEquals(VideoPreference.MAINTAIN_RESOLUTION, VideoPreference.valueAt(2));
        assertEquals(0, VideoPreference.positionOf(VideoPreference.MAINTAIN_FRAME_RATE));
        assertEquals(1, VideoPreference.positionOf(VideoPreference.BALANCED));
        assertEquals(2, VideoPreference.positionOf(VideoPreference.MAINTAIN_RESOLUTION));
        assertTrue(VideoPreference.isValid(VideoPreference.MAINTAIN_FRAME_RATE));
        assertTrue(VideoPreference.isValid(VideoPreference.BALANCED));
        assertTrue(VideoPreference.isValid(VideoPreference.MAINTAIN_RESOLUTION));
        assertFalse(VideoPreference.isValid(-1));
        assertEquals(VideoPreference.DEFAULT, VideoPreference.normalize(-1));
    }
}
