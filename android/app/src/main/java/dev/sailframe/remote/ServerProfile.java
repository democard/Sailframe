package dev.sailframe.remote;

/** A signaling endpoint and the exact trust policy selected for that endpoint. */
public final class ServerProfile {
    public enum TrustMode { SYSTEM, PRIVATE_CA }

    public final String id;
    public final String name;
    public final String host;
    public final int port;
    public final TrustMode trustMode;
    public final String caPin;
    public final boolean builtin;

    ServerProfile(String id, String name, String host, int port, TrustMode trustMode, String caPin) {
        this(id, name, host, port, trustMode, caPin, false);
    }

    ServerProfile(String id, String name, String host, int port, TrustMode trustMode,
                  String caPin, boolean builtin) {
        if (id == null || id.isEmpty() || name == null || name.isEmpty() ||
                host == null || host.isEmpty() || port < 1 || port > 65535 ||
                trustMode == null || caPin == null ||
                (trustMode == TrustMode.PRIVATE_CA && !isValidCaPin(caPin)) ||
                (trustMode == TrustMode.SYSTEM && !caPin.isEmpty()))
            throw new IllegalArgumentException("Invalid server profile");
        this.id = id;
        this.name = name;
        this.host = host;
        this.port = port;
        this.trustMode = trustMode;
        this.caPin = caPin;
        this.builtin = builtin;
    }

    public static boolean isValidCaPin(String pin) {
        if (pin == null || pin.length() != 44 || pin.charAt(43) != '=') return false;
        if (!pin.matches("[A-Za-z0-9+/]{43}=")) return false;
        // A 32-byte digest leaves two zero padding bits in the final data character.
        return "AEIMQUYcgkosw048".indexOf(pin.charAt(42)) >= 0;
    }

    public String address() { return host + ":" + port; }
    public String trustLabel() {
        return trustMode == TrustMode.PRIVATE_CA ? "私有 CA 指纹校验" : "系统证书校验";
    }
}