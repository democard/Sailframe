package dev.sailframe.remote;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Built-in endpoints shared with the Windows host build. */
final class ServerProfiles {
    static final ServerProfile PRIMARY = new ServerProfile(
            "primary", "主服务器", BuildConfig.DEFAULT_HOST.isEmpty()
                    ? "signal.example.com" : BuildConfig.DEFAULT_HOST, BuildConfig.DEFAULT_PORT,
            BuildConfig.SERVER_CA_PIN.isEmpty() ? ServerProfile.TrustMode.SYSTEM
                    : ServerProfile.TrustMode.PRIVATE_CA,
            BuildConfig.SERVER_CA_PIN);
    static final ServerProfile SECONDARY = new ServerProfile(
            "secondary", "备用服务器", BuildConfig.SECONDARY_HOST.isEmpty()
                    ? "backup.example.com" : BuildConfig.SECONDARY_HOST, BuildConfig.SECONDARY_PORT,
            BuildConfig.SECONDARY_CA_PIN.isEmpty() ? ServerProfile.TrustMode.SYSTEM
                    : ServerProfile.TrustMode.PRIVATE_CA,
            BuildConfig.SECONDARY_CA_PIN);
    private static final List<ServerProfile> BUILT_INS = Collections.unmodifiableList(
            Arrays.asList(PRIMARY, SECONDARY));

    private ServerProfiles() {}
    static List<ServerProfile> builtIns() { return BUILT_INS; }
    static ServerProfile byId(String id) {
        for (ServerProfile profile : BUILT_INS) if (profile.id.equals(id)) return profile;
        return null;
    }
    static ServerProfile byAddress(String host, int port) {
        for (ServerProfile profile : BUILT_INS)
            if (profile.port == port && profile.host.equalsIgnoreCase(host)) return profile;
        return null;
    }
}
