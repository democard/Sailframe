package dev.sailframe.remote.engine;

/** Parses the tab-delimited inbound-video details sent by engine/bridge.cpp. */
final class NetworkStats {
    final long videoBps;
    final long videoPackets;
    final float videoLoss;
    final String decoder;

    private NetworkStats(long videoBps, long videoPackets, float videoLoss, String decoder) {
        this.videoBps = videoBps;
        this.videoPackets = videoPackets;
        this.videoLoss = videoLoss;
        this.decoder = decoder;
    }

    static NetworkStats parse(String details) {
        String value = details == null ? "" : details;
        int first = value.indexOf('\t');
        if (first < 0) return unavailable(value);
        int second = value.indexOf('\t', first + 1);
        int third = second < 0 ? -1 : value.indexOf('\t', second + 1);
        int fourth = third < 0 ? -1 : value.indexOf('\t', third + 1);
        if (second < 0 || third < 0 || fourth >= 0) return unavailable("");

        String decoder = value.substring(third + 1);
        try {
            return new NetworkStats(
                    Long.parseLong(value.substring(0, first)),
                    Long.parseLong(value.substring(first + 1, second)),
                    Float.parseFloat(value.substring(second + 1, third)),
                    decoder);
        } catch (NumberFormatException malformedNumbers) {
            return unavailable(decoder);
        }
    }

    private static NetworkStats unavailable(String decoder) {
        return new NetworkStats(-1, -1, -1, decoder);
    }
}
