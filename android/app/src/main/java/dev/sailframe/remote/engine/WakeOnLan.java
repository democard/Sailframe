package dev.sailframe.remote.engine;

import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/** Pure Wake-on-LAN magic packet builder and LAN UDP broadcast sender. */
public final class WakeOnLan {
    private static final int[] PORTS = {9, 7};
    private static final int BURSTS = 3;
    private static final long BURST_GAP_MS = 60L;

    private WakeOnLan() {}

    public static boolean isValidMac(String mac) {
        if (mac == null) return false;
        String trimmed = mac.trim();
        if (trimmed.length() != 17) return false;
        char sep = trimmed.charAt(2);
        if (sep != ':' && sep != '-') return false;
        for (int i = 0; i < 6; i++) {
            int base = i * 3;
            if (hexValue(trimmed.charAt(base)) < 0 || hexValue(trimmed.charAt(base + 1)) < 0) {
                return false;
            }
            if (i < 5 && trimmed.charAt(base + 2) != sep) return false;
        }
        return true;
    }

    public static String normalizeMac(String mac) {
        if (!isValidMac(mac)) throw new IllegalArgumentException("Invalid MAC address");
        return mac.trim().replace('-', ':').toUpperCase(Locale.ROOT);
    }

    public static byte[] buildMagicPacket(String mac) {
        if (!isValidMac(mac)) throw new IllegalArgumentException("Invalid MAC address: " + mac);
        String trimmed = mac.trim();
        byte[] raw = new byte[6];
        for (int i = 0; i < 6; i++) {
            int hi = hexValue(trimmed.charAt(i * 3));
            int lo = hexValue(trimmed.charAt(i * 3 + 1));
            raw[i] = (byte) ((hi << 4) | lo);
        }
        byte[] packet = new byte[102];
        for (int i = 0; i < 6; i++) packet[i] = (byte) 0xff;
        for (int rep = 0; rep < 16; rep++) {
            System.arraycopy(raw, 0, packet, 6 + rep * 6, 6);
        }
        return packet;
    }

    public static boolean send(List<String> macs) {
        if (macs == null || macs.isEmpty()) return false;
        List<byte[]> packets = new ArrayList<>();
        for (String mac : macs) {
            if (isValidMac(mac)) packets.add(buildMagicPacket(mac));
        }
        if (packets.isEmpty()) return false;

        Set<InetAddress> targets = collectBroadcastAddresses();
        boolean sentAny = false;
        try (DatagramSocket socket = new DatagramSocket()) {
            socket.setBroadcast(true);
            for (int burst = 0; burst < BURSTS; burst++) {
                for (byte[] payload : packets) {
                    for (InetAddress target : targets) {
                        for (int port : PORTS) {
                            try {
                                socket.send(new DatagramPacket(payload, payload.length, target, port));
                                sentAny = true;
                            } catch (Exception ignored) {
                            }
                        }
                    }
                }
                if (burst + 1 < BURSTS) {
                    try {
                        Thread.sleep(BURST_GAP_MS);
                    } catch (InterruptedException e) {
                        Thread.currentThread().interrupt();
                        break;
                    }
                }
            }
        } catch (Exception ignored) {
            return false;
        }
        return sentAny;
    }

    private static Set<InetAddress> collectBroadcastAddresses() {
        Set<InetAddress> targets = new LinkedHashSet<>();
        try {
            targets.add(InetAddress.getByName("255.255.255.255"));
        } catch (Exception ignored) {
        }
        try {
            Enumeration<NetworkInterface> ifaces = NetworkInterface.getNetworkInterfaces();
            while (ifaces != null && ifaces.hasMoreElements()) {
                NetworkInterface iface = ifaces.nextElement();
                if (!iface.isUp() || iface.isLoopback()) continue;
                for (InterfaceAddress addr : iface.getInterfaceAddresses()) {
                    InetAddress bcast = addr.getBroadcast();
                    if (bcast instanceof Inet4Address) targets.add(bcast);
                }
            }
        } catch (Exception ignored) {
        }
        return targets;
    }

    private static int hexValue(char ch) {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    }
}
