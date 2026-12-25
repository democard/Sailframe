package dev.sailframe.remote.engine;

/** Parses the tab-delimited inbound-video details sent by engine/bridge.cpp. */
final class NetworkStats {
    final long videoBps;
    final long videoPackets;
    final float videoLoss;
    final String decoder;
    final long pendingReplaced, submitFailed;

    private NetworkStats(long videoBps, long videoPackets, float videoLoss, String decoder,
                         long pendingReplaced, long submitFailed) {
        this.videoBps = videoBps;
        this.videoPackets = videoPackets;
        this.videoLoss = videoLoss;
        this.decoder = decoder;
        this.pendingReplaced = pendingReplaced;
        this.submitFailed = submitFailed;
    }

    static NetworkStats parse(String details) {
        String value = details == null ? "" : details;
        // Older engines emit a decoder alone or the original four fields.
        String[] fields = value.split("\t", -1);
        if (fields.length == 1) return unavailable(value);
        if (fields.length != 4 && fields.length != 6) return unavailable("");
        long replaced = fields.length == 6 ? counter(fields[4]) : -1;
        long failed = fields.length == 6 ? counter(fields[5]) : -1;
        try {
            return new NetworkStats(Long.parseLong(fields[0]), Long.parseLong(fields[1]),
                    Float.parseFloat(fields[2]), fields[3], replaced, failed);
        } catch (NumberFormatException malformedNumbers) {
            return new NetworkStats(-1, -1, -1, fields[3], replaced, failed);
        }
    }

    private static long counter(String value) {
        try {
            return Math.max(-1, Long.parseLong(value));
        } catch (NumberFormatException malformedCounter) {
            return -1;
        }
    }

    private static NetworkStats unavailable(String decoder) {
        return new NetworkStats(-1, -1, -1, decoder, -1, -1);
    }
}
