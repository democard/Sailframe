package dev.sailframe.remote;

/**
 * Outgoing ICE route preference selected by the controller:
 * - {@link #AUTO}: direct-first with 550 ms head-start, falling back to TURN relay when needed.
 * - {@link #DIRECT}: strict direct/P2P only (blocks relay candidates).
 * - {@link #RELAY}: force TURN relay only.
 */
public final class RouteMode {
    public static final int AUTO = 0;
    public static final int DIRECT = 1;
    public static final int RELAY = 2;

    private RouteMode() {}

    public static int normalize(int mode) {
        return (mode >= AUTO && mode <= RELAY) ? mode : AUTO;
    }

    public static String label(int mode) {
        return switch (normalize(mode)) {
            case DIRECT -> "直连";
            case RELAY -> "中继";
            default -> "自动";
        };
    }

    public static boolean isDirectPath(String route) {
        return "局域网".equals(route) || "P2P".equals(route) || "直连".equals(route);
    }
}
