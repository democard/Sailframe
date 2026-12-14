package dev.sailframe.remote;

import android.content.Context;
import android.content.SharedPreferences;

/**
 * Each server profile stores its own remembered device ID and Keystore-sealed
 * ciphertext so switching servers preserves per-server credentials cleanly.
 * Changing a custom server's host or port clears only the custom slot.
 */
final class ConnectionSettings {
    private final SharedPreferences store;

    ConnectionSettings(Context context) {
        store = context.getSharedPreferences("connection", Context.MODE_PRIVATE);
    }

    String host() { return profile().host; }
    int port() { return profile().port; }

    private static String recentKey(ServerProfile p) {
        return "recent_" + p.id;
    }

    private static String accessKey(ServerProfile p) {
        return "access_" + p.id;
    }

    private void migrateLegacyRecent(ServerProfile target) {
        if (!store.contains("recent") && !store.contains("access")) return;
        String legacyRecent = store.getString("recent", "");
        String legacyAccess = store.getString("access", "");
        SharedPreferences.Editor edit = store.edit().remove("recent").remove("access");
        String rk = recentKey(target);
        String ak = accessKey(target);
        if (!store.contains(rk) && !legacyRecent.isEmpty()) edit.putString(rk, legacyRecent);
        if (!store.contains(ak) && !legacyAccess.isEmpty()) edit.putString(ak, legacyAccess);
        edit.apply();
    }

    ServerProfile profile() {
        String id = store.getString("server_id", "");
        if (!id.isEmpty()) {
            ServerProfile selected = ServerProfiles.byId(id);
            if (selected != null) {
                migrateLegacyRecent(selected);
                return selected;
            }
            if (id.equals("custom")) {
                ServerProfile custom = customProfile();
                migrateLegacyRecent(custom);
                return custom;
            }
        }

        // Upgrade the former single-server host/port preferences without losing a
        // known endpoint or its saved connection on the first launch after update.
        String oldHost = store.getString("host", BuildConfig.DEFAULT_HOST);
        int oldPort = store.getInt("port", BuildConfig.DEFAULT_PORT);
        ServerProfile migrated = ServerProfiles.byAddress(oldHost, oldPort);
        if (migrated != null) {
            store.edit().putString("server_id", migrated.id).remove("host").remove("port").apply();
            migrateLegacyRecent(migrated);
            return migrated;
        }
        if (store.contains("host") && oldHost != null && !oldHost.isEmpty()
                && oldPort >= 1 && oldPort <= 65535) {
            store.edit().putString("server_id", "custom")
                    .putString("custom_host", oldHost)
                    .putInt("custom_port", oldPort)
                    .remove("host").remove("port").apply();
            ServerProfile custom = customProfile();
            migrateLegacyRecent(custom);
            return custom;
        }
        migrateLegacyRecent(ServerProfiles.PRIMARY);
        return ServerProfiles.PRIMARY;
    }

    java.util.List<ServerProfile> profiles() {
        java.util.ArrayList<ServerProfile> profiles = new java.util.ArrayList<>(ServerProfiles.builtIns());
        ServerProfile custom = savedCustomProfile();
        if (custom != null) profiles.add(custom);
        return profiles;
    }

    boolean selectServer(ServerProfile selected) {
        if (selected == null) throw new IllegalArgumentException("Missing server profile");
        ServerProfile current = profile();
        boolean changed = !current.id.equals(selected.id)
                || !current.address().equalsIgnoreCase(selected.address());
        SharedPreferences.Editor edit = store.edit().putString("server_id", selected.id);
        if (selected.id.equals("custom")) {
            ServerProfile previousCustom = savedCustomProfile();
            if (previousCustom != null && !previousCustom.address().equalsIgnoreCase(selected.address())) {
                edit.remove("recent_custom").remove("access_custom");
            }
            edit.putString("custom_host", selected.host).putInt("custom_port", selected.port)
                    .remove("host").remove("port");
        } else {
            edit.remove("host").remove("port");
        }
        edit.apply();
        return changed;
    }

    /** Keeps the former manual host/port entry usable as a system-trust profile. */
    boolean server(String host, int port) {
        if (host == null || host.isEmpty() || port < 1 || port > 65535)
            throw new IllegalArgumentException("Invalid server endpoint");
        return selectServer(new ServerProfile("custom", "自定义服务器", host, port,
                ServerProfile.TrustMode.SYSTEM, ""));
    }

    private ServerProfile savedCustomProfile() {
        String host = store.getString("custom_host", "");
        int port = store.getInt("custom_port", 0);
        if (host == null || host.isEmpty() || port < 1 || port > 65535) {
            host = store.getString("host", "");
            port = store.getInt("port", 0);
        }
        if (host == null || host.isEmpty() || port < 1 || port > 65535) return null;
        return new ServerProfile("custom", "自定义服务器", host, port,
                ServerProfile.TrustMode.SYSTEM, "");
    }

    private ServerProfile customProfile() {
        ServerProfile custom = savedCustomProfile();
        return custom != null ? custom : ServerProfiles.PRIMARY;
    }

    int quality() {
        return store.getInt("quality", 2);
    }

    int fps() {
        return store.getInt("fps", 60);
    }

    int videoPreference() {
        return VideoPreference.normalize(store.getInt("video_preference", VideoPreference.DEFAULT));
    }

    int routeMode() {
        if (store.contains("route_mode")) {
            return RouteMode.normalize(store.getInt("route_mode", RouteMode.AUTO));
        }
        return store.getBoolean("relay", false) ? RouteMode.RELAY : RouteMode.AUTO;
    }

    boolean relay() {
        return routeMode() == RouteMode.RELAY;
    }

    boolean tabletFn() {
        return store.getBoolean("fn", true);
    }

    boolean rightAltEsc() {
        return store.getBoolean("alt", false);
    }

    boolean hud() {
        return store.getBoolean("hud", false);
    }

    void hud(boolean enabled) {
        store.edit().putBoolean("hud", enabled).apply();
    }

    String recent() {
        return store.getString(recentKey(profile()), "");
    }

    void picture(int quality, int fps) {
        picture(quality, fps, videoPreference());
    }

    void picture(int quality, int fps, int preference) {
        if (!VideoPreference.isValid(preference))
            throw new IllegalArgumentException("Invalid video preference");
        store.edit().putInt("quality", quality).putInt("fps", fps)
                .putInt("video_preference", preference).apply();
    }

    void routeMode(int mode) {
        int normalized = RouteMode.normalize(mode);
        store.edit().putInt("route_mode", normalized)
                .putBoolean("relay", normalized == RouteMode.RELAY)
                .apply();
    }

    void relay(boolean enabled) {
        routeMode(enabled ? RouteMode.RELAY : RouteMode.AUTO);
    }

    void tabletFn(boolean enabled) {
        store.edit().putBoolean("fn", enabled).apply();
    }

    void rightAltEsc(boolean enabled) {
        store.edit().putBoolean("alt", enabled).apply();
    }

    String access(String id) {
        ServerProfile current = profile();
        return !id.isEmpty() && id.equals(store.getString(recentKey(current), ""))
                ? store.getString(accessKey(current), "") : "";
    }

    void rememberConnection(String id, String sealedAccess) {
        ServerProfile current = profile();
        store.edit().putString(recentKey(current), id)
                .putString(accessKey(current), sealedAccess).apply();
    }

    void forgetAccess(String id) {
        ServerProfile current = profile();
        if (id.equals(store.getString(recentKey(current), "")))
            store.edit().remove(accessKey(current)).apply();
    }

    void forgetRecent() {
        ServerProfile current = profile();
        store.edit().remove(recentKey(current)).remove(accessKey(current)).apply();
    }
}