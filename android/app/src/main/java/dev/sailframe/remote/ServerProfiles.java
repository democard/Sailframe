package dev.sailframe.remote;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Optional built-in endpoints; empty in the unified public release. */
final class ServerProfiles {
    private static final List<ServerProfile> BUILT_INS = build();

    private ServerProfiles() {}

    private static List<ServerProfile> build() {
        ArrayList<ServerProfile> list = new ArrayList<>();
        if (!BuildConfig.DEFAULT_HOST.isEmpty()) {
            list.add(new ServerProfile(
                    "primary",
                    BuildConfig.DEFAULT_NAME.isEmpty() ? BuildConfig.DEFAULT_HOST : BuildConfig.DEFAULT_NAME,
                    BuildConfig.DEFAULT_HOST,
                    BuildConfig.DEFAULT_PORT,
                    BuildConfig.SERVER_CA_PIN.isEmpty() ? ServerProfile.TrustMode.SYSTEM
                            : ServerProfile.TrustMode.PRIVATE_CA,
                    BuildConfig.SERVER_CA_PIN,
                    true));
        }
        if (!BuildConfig.SECONDARY_HOST.isEmpty()) {
            list.add(new ServerProfile(
                    "secondary",
                    BuildConfig.SECONDARY_NAME.isEmpty() ? BuildConfig.SECONDARY_HOST : BuildConfig.SECONDARY_NAME,
                    BuildConfig.SECONDARY_HOST,
                    BuildConfig.SECONDARY_PORT,
                    BuildConfig.SECONDARY_CA_PIN.isEmpty() ? ServerProfile.TrustMode.SYSTEM
                            : ServerProfile.TrustMode.PRIVATE_CA,
                    BuildConfig.SECONDARY_CA_PIN,
                    true));
        }
        return Collections.unmodifiableList(list);
    }

    static List<ServerProfile> builtIns() { return BUILT_INS; }

    static ServerProfile byId(String id) {
        if (id == null) return null;
        for (ServerProfile profile : BUILT_INS) if (profile.id.equals(id)) return profile;
        return null;
    }

    static ServerProfile byAddress(String host, int port) {
        if (host == null) return null;
        for (ServerProfile profile : BUILT_INS)
            if (profile.port == port && profile.host.equalsIgnoreCase(host)) return profile;
        return null;
    }
}