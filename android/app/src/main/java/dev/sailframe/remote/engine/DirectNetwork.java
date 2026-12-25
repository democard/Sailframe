package dev.sailframe.remote.engine;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;

/**
 * Binds this process to the best active physical network when a VPN is active,
 * bypassing virtual TUN routing while keeping a clean fallback path for strict
 * VPNs that disallow bypass.
 */
final class DirectNetwork {
    private final ConnectivityManager cm;
    private boolean bound;

    DirectNetwork(Context context) {
        ConnectivityManager manager = null;
        if (context != null) {
            try {
                Object service = context.getSystemService(Context.CONNECTIVITY_SERVICE);
                if (service instanceof ConnectivityManager) {
                    manager = (ConnectivityManager) service;
                }
            } catch (RuntimeException ignored) {
                manager = null;
            }
        }
        this.cm = manager;
    }

    static int scoreNetwork(boolean hasInternet, boolean notVpn, boolean validated,
                            boolean ethernet, boolean wifi, boolean cellular) {
        if (!hasInternet || !notVpn) return -1;
        int score = ethernet ? 300 : wifi ? 200 : cellular ? 100 : 50;
        if (validated) score += 10;
        return score;
    }

    boolean bindIfVpnActive() {
        if (cm == null) return false;
        try {
            Network active = cm.getActiveNetwork();
            NetworkCapabilities activeCaps = active != null ? cm.getNetworkCapabilities(active) : null;
            if (activeCaps == null || !activeCaps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) {
                release();
                return false;
            }

            Network best = null;
            int bestScore = -1;
            Network[] networks = cm.getAllNetworks();
            if (networks != null) {
                for (Network network : networks) {
                    NetworkCapabilities caps = cm.getNetworkCapabilities(network);
                    if (caps == null) continue;
                    int score = scoreNetwork(
                            caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET),
                            caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN),
                            caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED),
                            caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET),
                            caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI),
                            caps.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR));
                    if (score > bestScore) {
                        bestScore = score;
                        best = network;
                    }
                }
            }
            if (best == null) {
                release();
                return false;
            }
            if (cm.bindProcessToNetwork(best)) {
                bound = true;
                return true;
            }
        } catch (RuntimeException ignored) {
            // Fall through to release/unbound routing.
        }
        release();
        return false;
    }

    boolean isBound() {
        return bound;
    }

    void release() {
        if (!bound || cm == null) {
            bound = false;
            return;
        }
        bound = false;
        try {
            cm.bindProcessToNetwork(null);
        } catch (RuntimeException ignored) {
            // Process teardown or restricted network state.
        }
    }
}
