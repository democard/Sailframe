package dev.sailframe.remote.engine;

import org.junit.Test;

import static org.junit.Assert.assertEquals;

public class NetworkStatsTest {
    @Test public void parsesThreeTabsAndPreservesTheDecoderTail() {
        NetworkStats stats = NetworkStats.parse("1536000\t920\t0.025\tOMX.hisi.video.decoder.hevc");

        assertEquals(1_536_000, stats.videoBps);
        assertEquals(920, stats.videoPackets);
        assertEquals(.025f, stats.videoLoss, .00001f);
        assertEquals("OMX.hisi.video.decoder.hevc", stats.decoder);
    }

    @Test public void malformedNumbersDoNotHideTheDecoder() {
        NetworkStats stats = NetworkStats.parse("unknown\t920\tbad\tHEVC decoder");

        assertEquals(-1, stats.videoBps);
        assertEquals(-1, stats.videoPackets);
        assertEquals(-1f, stats.videoLoss, 0);
        assertEquals("HEVC decoder", stats.decoder);
    }

    @Test public void decoderOnlyLegacyDetailsRemainAvailable() {
        NetworkStats stats = NetworkStats.parse("HEVC");

        assertEquals(-1, stats.videoBps);
        assertEquals(-1, stats.videoPackets);
        assertEquals("HEVC", stats.decoder);
    }

    @Test public void unexpectedTabCountIsNotDisplayedAsCodecText() {
        NetworkStats stats = NetworkStats.parse("100\t20\t0.1\tHEVC\textra");

        assertEquals(-1, stats.videoBps);
        assertEquals(-1, stats.videoPackets);
        assertEquals("", stats.decoder);
    }
}
