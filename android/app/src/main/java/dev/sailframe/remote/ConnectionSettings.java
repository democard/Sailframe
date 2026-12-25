package dev.sailframe.remote;

import android.content.Context;
import android.content.SharedPreferences;
import dev.sailframe.remote.engine.SavedAccess;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * Stores per-server remembered device IDs, Keystore-sealed passwords, and WoL MACs alongside
 * a unified list of custom servers (compatible with Windows {@code servers.json}).
 * Orphaned legacy credentials are recovered cryptographically via {@link SavedAccess#matches}
 * whenever a matching server endpoint is configured or imported.
 */
final class ConnectionSettings {
    private static final String KEY_CUSTOM_SERVERS = "custom_servers_json";
    private final Context appContext;
    private final SharedPreferences store;

    ConnectionSettings(Context context) {
        appContext = context.getApplicationContext();
        store = context.getSharedPreferences("connection", Context.MODE_PRIVATE);
    }

    String host() {
        ServerProfile p = profile();
        return p == null ? "" : p.host;
    }

    int port() {
        ServerProfile p = profile();
        return p == null ? 9090 : p.port;
    }

    private static String recentKey(ServerProfile p) { return "recent_" + p.id; }
    private static String accessKey(ServerProfile p) { return "access_" + p.id; }
    private static String wolMacsKey(ServerProfile p) { return "wol_macs_" + p.id; }

    private void migrateLegacyRecent(ServerProfile target) {
        if (target == null || (!store.contains("recent") && !store.contains("access"))) return;
        String legacyRecent = store.getString("recent", "");
        String legacyAccess = store.getString("access", "");
        SharedPreferences.Editor edit = store.edit().remove("recent").remove("access");
        String rk = recentKey(target);
        String ak = accessKey(target);
        if (!store.contains(rk) && !legacyRecent.isEmpty()) edit.putString(rk, legacyRecent);
        if (!store.contains(ak) && !legacyAccess.isEmpty()) edit.putString(ak, legacyAccess);
        edit.apply();
    }

    private List<ServerProfile> loadCustomServers() {
        if (!store.contains(KEY_CUSTOM_SERVERS)) {
            String host = store.getString("custom_host", "");
            int port = store.getInt("custom_port", 0);
            if (host == null || host.isEmpty() || port < 1 || port > 65535) {
                host = store.getString("host", "");
                port = store.getInt("port", 0);
            }
            if (host != null && !host.isEmpty() && port >= 1 && port <= 65535
                    && ServerConfigJson.isValidHost(host) && ServerProfiles.byAddress(host, port) == null) {
                ServerProfile migrated = new ServerProfile("custom", "自定义服务器", host, port,
                        ServerProfile.TrustMode.SYSTEM, "", false);
                List<ServerProfile> list = Collections.singletonList(migrated);
                store.edit()
                        .putString(KEY_CUSTOM_SERVERS, ServerConfigJson.serialize(list, "custom"))
                        .remove("custom_host").remove("custom_port")
                        .remove("host").remove("port")
                        .apply();
                return new ArrayList<>(list);
            }
            return new ArrayList<>();
        }
        String raw = store.getString(KEY_CUSTOM_SERVERS, "");
        return new ArrayList<>(ServerConfigJson.parse(raw).custom);
    }

    private void saveCustomServers(List<ServerProfile> custom, String selectedId) {
        store.edit()
                .putString(KEY_CUSTOM_SERVERS, ServerConfigJson.serialize(custom, selectedId))
                .apply();
    }

    private static ServerProfile findById(List<ServerProfile> list, String id) {
        if (id == null || id.isEmpty()) return null;
        for (ServerProfile p : list) if (p.id.equals(id)) return p;
        return null;
    }

    private static ServerProfile findByAddress(List<ServerProfile> list, String host, int port) {
        for (ServerProfile p : list)
            if (p.port == port && p.host.equalsIgnoreCase(host)) return p;
        return null;
    }

    List<ServerProfile> customProfiles() {
        return loadCustomServers();
    }

    List<ServerProfile> profiles() {
        ArrayList<ServerProfile> all = new ArrayList<>(ServerProfiles.builtIns());
        all.addAll(loadCustomServers());
        return all;
    }

    ServerProfile profile() {
        List<ServerProfile> all = profiles();
        String id = store.getString("server_id", "");
        if (!id.isEmpty()) {
            ServerProfile selected = findById(all, id);
            if (selected != null) {
                migrateLegacyRecent(selected);
                return selected;
            }
        }

        // Upgrade legacy single-server host/port preferences if present.
        String oldHost = store.getString("host", "");
        int oldPort = store.getInt("port", 0);
        if (oldHost != null && !oldHost.isEmpty() && oldPort >= 1 && oldPort <= 65535) {
            ServerProfile matched = findByAddress(all, oldHost, oldPort);
            if (matched != null) {
                store.edit().putString("server_id", matched.id).remove("host").remove("port").apply();
                migrateLegacyRecent(matched);
                return matched;
            }
        }

        if (!all.isEmpty()) {
            ServerProfile fallback = all.get(0);
            migrateLegacyRecent(fallback);
            return fallback;
        }
        return null;
    }

    boolean selectServer(ServerProfile selected) {
        if (selected == null) throw new IllegalArgumentException("Missing server profile");
        ServerProfile current = profile();
        boolean changed = current == null
                || !current.id.equals(selected.id)
                || !current.address().equalsIgnoreCase(selected.address())
                || !current.caPin.equals(selected.caPin);
        SharedPreferences.Editor edit = store.edit()
                .putString("server_id", selected.id)
                .remove("host").remove("port");
        edit.apply();
        if (!selected.builtin) {
            List<ServerProfile> custom = loadCustomServers();
            if (findById(custom, selected.id) == null) {
                custom.add(selected);
                saveCustomServers(custom, selected.id);
            }
        }
        migrateOrphanedCredentials(selected);
        return changed;
    }

    /** Creates or updates a custom server profile and selects it. */
    ServerProfile upsertCustomServer(String existingId, String name, String host, int port, String caPin) {
        String cleanHost = host == null ? "" : host.trim();
        String cleanPin = caPin == null ? "" : caPin.trim();
        String cleanName = name == null ? "" : name.trim();
        if (!ServerConfigJson.isValidHost(cleanHost) || port < 1 || port > 65535) {
            throw new IllegalArgumentException("Invalid server endpoint");
        }
        if (!cleanPin.isEmpty() && !ServerProfile.isValidCaPin(cleanPin)) {
            throw new IllegalArgumentException("Invalid CA pin");
        }
        if (cleanName.isEmpty()) cleanName = cleanHost;
        ServerProfile.TrustMode mode = cleanPin.isEmpty()
                ? ServerProfile.TrustMode.SYSTEM : ServerProfile.TrustMode.PRIVATE_CA;

        List<ServerProfile> custom = loadCustomServers();
        int replaceIdx = -1;
        String id = existingId == null ? "" : existingId.trim();
        if (!id.isEmpty()) {
            for (int i = 0; i < custom.size(); i++) {
                if (custom.get(i).id.equals(id)) { replaceIdx = i; break; }
            }
        }
        if (replaceIdx < 0) {
            for (int i = 0; i < custom.size(); i++) {
                ServerProfile candidate = custom.get(i);
                if (candidate.port == port && candidate.host.equalsIgnoreCase(cleanHost)) {
                    replaceIdx = i;
                    id = candidate.id;
                    break;
                }
            }
        }
        if (replaceIdx >= 0) {
            ServerProfile prev = custom.get(replaceIdx);
            ServerProfile updated = new ServerProfile(prev.id, cleanName, cleanHost, port, mode, cleanPin, false);
            if (!prev.address().equalsIgnoreCase(updated.address())) {
                store.edit()
                        .remove(recentKey(prev))
                        .remove(accessKey(prev))
                        .remove(wolMacsKey(prev))
                        .apply();
            }
            custom.set(replaceIdx, updated);
            saveCustomServers(custom, updated.id);
            store.edit().putString("server_id", updated.id).remove("host").remove("port").apply();
            migrateOrphanedCredentials(updated);
            return updated;
        }
        if (!ServerConfigJson.isValidCustomId(id) || findById(custom, id) != null) {
            id = allocateCustomId(custom);
        }
        ServerProfile created = new ServerProfile(id, cleanName, cleanHost, port, mode, cleanPin, false);
        custom.add(created);
        saveCustomServers(custom, created.id);
        store.edit().putString("server_id", created.id).remove("host").remove("port").apply();
        migrateOrphanedCredentials(created);
        return created;
    }

    /** Convenience wrapper for legacy single custom slot callers and tests. */
    boolean server(String host, int port) {
        ServerProfile current = profile();
        ServerProfile updated = upsertCustomServer("custom", "自定义服务器", host, port, "");
        return current == null
                || !current.id.equals(updated.id)
                || !current.address().equalsIgnoreCase(updated.address())
                || !current.caPin.equals(updated.caPin);
    }

    boolean removeCustomServer(String id) {
        if (id == null || id.isEmpty()) return false;
        List<ServerProfile> custom = loadCustomServers();
        int idx = -1;
        for (int i = 0; i < custom.size(); i++) {
            if (custom.get(i).id.equals(id)) { idx = i; break; }
        }
        if (idx < 0) return false;
        ServerProfile removed = custom.remove(idx);
        List<ServerProfile> remaining = new ArrayList<>(ServerProfiles.builtIns());
        remaining.addAll(custom);
        String currentId = store.getString("server_id", "");
        String nextId = currentId.equals(id)
                ? (remaining.isEmpty() ? "" : remaining.get(0).id) : currentId;
        SharedPreferences.Editor edit = store.edit()
                .remove(recentKey(removed))
                .remove(accessKey(removed))
                .remove(wolMacsKey(removed))
                .putString(KEY_CUSTOM_SERVERS, ServerConfigJson.serialize(custom, nextId));
        if (nextId.isEmpty()) edit.remove("server_id");
        else edit.putString("server_id", nextId);
        edit.apply();
        return true;
    }

    int importServersJson(String raw) {
        ServerConfigJson.Parsed parsed = ServerConfigJson.parse(raw);
        if (parsed.custom.isEmpty()) return 0;

        List<ServerProfile> custom = loadCustomServers();
        String mappedSelected = "";
        String firstId = "";
        for (ServerProfile incoming : parsed.custom) {
            int matchIdx = -1;
            for (int i = 0; i < custom.size(); i++) {
                ServerProfile existing = custom.get(i);
                if (existing.port == incoming.port && existing.host.equalsIgnoreCase(incoming.host)) {
                    matchIdx = i;
                    break;
                }
            }
            ServerProfile saved;
            if (matchIdx >= 0) {
                ServerProfile existing = custom.get(matchIdx);
                saved = new ServerProfile(existing.id, incoming.name, incoming.host, incoming.port,
                        incoming.trustMode, incoming.caPin, false);
                custom.set(matchIdx, saved);
            } else {
                String id = ServerConfigJson.isValidCustomId(incoming.id) && findById(custom, incoming.id) == null
                        ? incoming.id : allocateCustomId(custom);
                saved = new ServerProfile(id, incoming.name, incoming.host, incoming.port,
                        incoming.trustMode, incoming.caPin, false);
                custom.add(saved);
            }
            if (firstId.isEmpty()) firstId = saved.id;
            if (incoming.id.equals(parsed.selectedId)) mappedSelected = saved.id;
        }
        String selected = !mappedSelected.isEmpty() ? mappedSelected : firstId;
        saveCustomServers(custom, selected);
        store.edit().putString("server_id", selected).remove("host").remove("port").apply();
        for (ServerProfile profile : custom) {
            migrateOrphanedCredentials(profile);
        }
        return parsed.custom.size();
    }

    String exportServersJson() {
        ServerProfile current = profile();
        return ServerConfigJson.serialize(loadCustomServers(), current == null ? "" : current.id);
    }

    private static String allocateCustomId(List<ServerProfile> existing) {
        int n = 1;
        while (true) {
            String candidate = "srv-" + n++;
            if (findById(existing, candidate) == null) return candidate;
        }
    }

    /**
     * Recovers saved device ID, Keystore-sealed access token, and WoL MACs from orphaned
     * {@code access_<oldSlot>} entries without referencing any built-in server names or IPs.
     */
    private void migrateOrphanedCredentials(ServerProfile target) {
        if (target == null || !store.getString(recentKey(target), "").isEmpty()) return;
        Set<String> activeIds = new HashSet<>();
        for (ServerProfile p : profiles()) activeIds.add(p.id);
        for (String key : new ArrayList<>(store.getAll().keySet())) {
            if (!key.startsWith("access_")) continue;
            String slotId = key.substring("access_".length());
            if (slotId.isEmpty() || activeIds.contains(slotId)) continue;
            String oldRecent = store.getString("recent_" + slotId, "");
            String oldAccess = store.getString(key, "");
            if (!oldRecent.matches("[0-9]{9}") || oldAccess.isEmpty()) continue;
            if (!SavedAccess.matches(appContext, target.host, target.port, oldRecent, oldAccess)) continue;
            SharedPreferences.Editor edit = store.edit()
                    .putString(recentKey(target), oldRecent)
                    .putString(accessKey(target), oldAccess);
            String oldWolKey = "wol_macs_" + slotId;
            if (store.contains(oldWolKey)) {
                edit.putString(wolMacsKey(target), store.getString(oldWolKey, ""));
            }
            edit.apply();
            return;
        }
    }

    int quality() { return store.getInt("quality", 2); }
    int fps() { return store.getInt("fps", 60); }

    int videoPreference() {
        return VideoPreference.normalize(store.getInt("video_preference", VideoPreference.DEFAULT));
    }

    int routeMode() {
        if (store.contains("route_mode")) {
            return RouteMode.normalize(store.getInt("route_mode", RouteMode.AUTO));
        }
        return store.getBoolean("relay", false) ? RouteMode.RELAY : RouteMode.AUTO;
    }

    boolean relay() { return routeMode() == RouteMode.RELAY; }
    boolean tabletFn() { return store.getBoolean("fn", true); }
    boolean rightAltEsc() { return store.getBoolean("alt", false); }
    boolean hud() { return store.getBoolean("hud", false); }
    void hud(boolean enabled) { store.edit().putBoolean("hud", enabled).apply(); }
    boolean remoteAudio() { return store.getBoolean("remote_audio", true); }
    void remoteAudio(boolean enabled) { store.edit().putBoolean("remote_audio", enabled).apply(); }
    boolean hostMuted() { return store.getBoolean("host_muted_v2", true); }
    void hostMuted(boolean enabled) { store.edit().putBoolean("host_muted_v2", enabled).apply(); }
    boolean privacyScreen() { return store.getBoolean("privacy_screen", false); }
    void privacyScreen(boolean enabled) { store.edit().putBoolean("privacy_screen", enabled).apply(); }
    boolean bypassProxy() { return store.getBoolean("bypass_proxy", true); }
    void bypassProxy(boolean enabled) { store.edit().putBoolean("bypass_proxy", enabled).apply(); }
    boolean autoPip() { return store.getBoolean("auto_pip_v2", true); }
    void autoPip(boolean enabled) { store.edit().putBoolean("auto_pip_v2", enabled).apply(); }
    boolean notificationPrompted() { return store.getBoolean("notif_prompted", false); }
    void markNotificationPrompted() { store.edit().putBoolean("notif_prompted", true).apply(); }

    String recent() {
        ServerProfile current = profile();
        return current == null ? "" : store.getString(recentKey(current), "");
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

    void relay(boolean enabled) { routeMode(enabled ? RouteMode.RELAY : RouteMode.AUTO); }
    void tabletFn(boolean enabled) { store.edit().putBoolean("fn", enabled).apply(); }
    void rightAltEsc(boolean enabled) { store.edit().putBoolean("alt", enabled).apply(); }

    String access(String id) {
        ServerProfile current = profile();
        if (current == null) return "";
        return !id.isEmpty() && id.equals(store.getString(recentKey(current), ""))
                ? store.getString(accessKey(current), "") : "";
    }

    void rememberConnection(String id, String sealedAccess) {
        ServerProfile current = profile();
        if (current == null) return;
        store.edit().putString(recentKey(current), id)
                .putString(accessKey(current), sealedAccess).apply();
    }

    void forgetAccess(String id) {
        ServerProfile current = profile();
        if (current == null) return;
        if (id.equals(store.getString(recentKey(current), "")))
            store.edit().remove(accessKey(current)).apply();
    }

    List<String> wolMacs(String id) {
        ServerProfile current = profile();
        if (current == null || id == null || id.isEmpty()
                || !id.equals(store.getString(recentKey(current), ""))) {
            return Collections.emptyList();
        }
        String raw = store.getString(wolMacsKey(current), "");
        if (raw == null || raw.isEmpty()) return Collections.emptyList();
        ArrayList<String> out = new ArrayList<>();
        for (String part : raw.split(",")) {
            if (dev.sailframe.remote.engine.WakeOnLan.isValidMac(part)) {
                out.add(dev.sailframe.remote.engine.WakeOnLan.normalizeMac(part));
            }
        }
        return out;
    }

    void saveWolMacs(String id, List<String> macs) {
        ServerProfile current = profile();
        if (current == null || id == null || id.isEmpty()) return;
        if (!id.equals(store.getString(recentKey(current), ""))) return;
        StringBuilder sb = new StringBuilder();
        if (macs != null) {
            for (String mac : macs) {
                if (!dev.sailframe.remote.engine.WakeOnLan.isValidMac(mac)) continue;
                if (sb.length() > 0) sb.append(',');
                sb.append(dev.sailframe.remote.engine.WakeOnLan.normalizeMac(mac));
            }
        }
        String value = sb.toString();
        SharedPreferences.Editor edit = store.edit();
        if (value.isEmpty()) edit.remove(wolMacsKey(current));
        else edit.putString(wolMacsKey(current), value);
        edit.apply();
    }

    void forgetRecent() {
        ServerProfile current = profile();
        if (current == null) return;
        store.edit().remove(recentKey(current)).remove(accessKey(current))
                .remove(wolMacsKey(current)).apply();
    }
}