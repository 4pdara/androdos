// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.net.MacAddress;
import android.net.wifi.ScanResult;
import android.net.wifi.WifiConfiguration;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.net.wifi.WifiNetworkSpecifier;
import android.net.wifi.WifiSsid;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.PatternMatcher;
import android.os.Process;
import android.os.SystemClock;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * The PC's Wi-Fi as the engine tells of it (engine/src/wifi.cpp, art/framework/WIFI-HOST.md): the network the PC is on, the
 * networks around it, and joining one an app describes, which the user is asked about each time. Names of networks come only
 * while the user allows the app the location, as on Android. Setting up a smart device is what apps need it for.
 */
final class HostWifi {
    private static final long FRESH_MILLIS = 2000;
    /** What a radio needs for a whole scan. */
    private static final int SCAN_MILLIS = 4000;
    private static final int LOOK_MILLIS = 3000;

    interface Join {
        void joined();

        void failed();

        /** The PC is no longer on that network. */
        void lost();
    }

    /** One line of the engine about a network. */
    static final class Entry {
        final byte[] ssid;
        final String bssid;
        final int frequency;
        final int level;
        final String security;

        private Entry(byte[] ssid, String bssid, int frequency, int level, String security) {
            this.ssid = ssid;
            this.bssid = bssid;
            this.frequency = frequency;
            this.level = level;
            this.security = security;
        }

        static Entry of(String line) {
            String[] parts = line.split(" ");
            if (parts.length != 5) {
                return null;
            }
            try {
                byte[] name = new byte["-".equals(parts[0]) ? 0 : parts[0].length() / 2];
                for (int i = 0; i < name.length; i++) {
                    name[i] = (byte) Integer.parseInt(parts[0].substring(2 * i, 2 * i + 2), 16);
                }
                return new Entry(name, parts[1], Integer.parseInt(parts[2]), Integer.parseInt(parts[3]), parts[4]);
            } catch (NumberFormatException e) {
                return null;
            }
        }

        /** As Android's scans write it. */
        String capabilities() {
            switch (security) {
                case "wep": return "[WEP][ESS]";
                case "wpa": return "[WPA-PSK-TKIP][ESS]";
                case "wpa2": return "[WPA2-PSK-CCMP][RSN-PSK-CCMP][ESS]";
                case "wpa3": return "[RSN-SAE-CCMP][ESS][MFPR][MFPC]";
                case "enterprise": return "[WPA2-EAP/SHA1-CCMP][RSN-EAP/SHA1-CCMP][ESS]";
                default: return "[ESS]";
            }
        }

        int type() {
            switch (security) {
                case "wep": return WifiInfo.SECURITY_TYPE_WEP;
                case "wpa":
                case "wpa2": return WifiInfo.SECURITY_TYPE_PSK;
                case "wpa3": return WifiInfo.SECURITY_TYPE_SAE;
                case "enterprise": return WifiInfo.SECURITY_TYPE_EAP;
                default: return WifiInfo.SECURITY_TYPE_OPEN;
            }
        }
    }

    private static final Object LOCK = new Object();
    private static HostChannel channel;
    private static boolean opened;
    private static Handler worker;
    /** A question about a network waits for the user: the channel is busy, and the last answers hold. */
    private static volatile boolean joining;
    private static String state = "none";
    private static long asked = -FRESH_MILLIS;
    private static Join joined;

    private HostWifi() {}

    private static String exchange(String message) {
        HostChannel to;
        synchronized (LOCK) {
            if (!opened) {
                opened = true;
                channel = HostChannel.open("wifi open");
            }
            to = channel;
        }
        return to == null ? "failed" : to.exchange(HostChannel.bytes(message));
    }

    private static Handler worker() {
        synchronized (LOCK) {
            if (worker == null) {
                HandlerThread thread = new HandlerThread("AndroDos Wi-Fi");
                thread.setDaemon(true);
                thread.start();
                worker = new Handler(thread.getLooper());
            }
            return worker;
        }
    }

    /** Whether the app may know the names of networks: they tell where it is. */
    static boolean allowed() {
        return HostPermissions.holds(Manifest.permission.ACCESS_FINE_LOCATION, Process.myUid())
                || old() && HostPermissions.holds(Manifest.permission.ACCESS_COARSE_LOCATION, Process.myUid());
    }

    /** Whether the app is from before API 29, when apps joined networks by themselves (WifiManager.addNetwork). */
    static boolean old() {
        return HostActivityLauncher.applicationInfo().targetSdkVersion < android.os.Build.VERSION_CODES.Q;
    }

    /** The engine's answer to "state", at most two seconds old. */
    static String state() {
        synchronized (LOCK) {
            if (joining || SystemClock.elapsedRealtime() - asked < FRESH_MILLIS) {
                return state;
            }
        }
        String now = exchange("state");
        synchronized (LOCK) {
            state = now;
            asked = SystemClock.elapsedRealtime();
        }
        return now;
    }

    /** The network the PC is on over Wi-Fi, or null: none, or the app may not know. */
    static Entry connection() {
        String now = allowed() ? state() : "hidden";
        return now.startsWith("on ") ? Entry.of(now.substring(3)) : null;
    }

    /** Whether a scan was started; {@code done} runs when its results are there. */
    static boolean scan(final Runnable done) {
        if (!allowed()) {
            return false;
        }
        String now = state();
        if (now.equals("none") || now.equals("blocked") || now.equals("failed")) {
            return false;
        }
        worker().post(new Runnable() {
            @Override
            public void run() {
                String answer = exchange("scan");
                HostLog.record("wifi.scan " + answer);
                worker().postDelayed(done, SCAN_MILLIS);
            }
        });
        return true;
    }

    static List<ScanResult> results() {
        List<ScanResult> results = new ArrayList<>();
        if (!allowed() || joining) {
            return results;
        }
        String[] lines = exchange("results").split("\n");
        if (!"networks".equals(lines[0])) {
            return results;
        }
        long now = SystemClock.elapsedRealtime() * 1000;
        for (int i = 1; i < lines.length; i++) {
            Entry entry = Entry.of(lines[i]);
            if (entry == null) {
                continue;
            }
            ScanResult result = new ScanResult();
            result.setWifiSsid(WifiSsid.fromBytes(entry.ssid));
            result.SSID = text(entry.ssid);
            result.BSSID = entry.bssid;
            result.capabilities = entry.capabilities();
            result.level = entry.level;
            result.frequency = entry.frequency;
            result.timestamp = now;
            results.add(result);
        }
        return results;
    }

    /** As ScanResult.SSID: UTF-8 text, or WifiManager's word for a name that is none. */
    private static String text(byte[] ssid) {
        try {
            return StandardCharsets.UTF_8.newDecoder().decode(java.nio.ByteBuffer.wrap(ssid)).toString();
        } catch (java.nio.charset.CharacterCodingException e) {
            return WifiManager.UNKNOWN_SSID;
        }
    }

    private static String hex(byte[] bytes) {
        StringBuilder out = new StringBuilder();
        for (byte b : bytes) {
            out.append(Character.forDigit(b >> 4 & 15, 16)).append(Character.forDigit(b & 15, 16));
        }
        return out.length() == 0 ? "-" : out.toString();
    }

    /** {@code key} as WifiConfiguration has it: in quotes, or 64 hexadecimal digits; null for an open network. */
    private static String secret(String key, boolean sae) {
        if (key == null) {
            return " open -";
        }
        String plain = key.length() > 1 && key.startsWith("\"") && key.endsWith("\"") ? key.substring(1, key.length() - 1) : key;
        return (sae ? " wpa3 " : " wpa2 ") + hex(plain.getBytes(StandardCharsets.UTF_8));
    }

    /** The request for what a WifiNetworkSpecifier describes, or null for what the PC cannot look for. */
    static String request(WifiNetworkSpecifier wanted) {
        WifiConfiguration how = wanted.wifiConfiguration;
        if (how != null && (how.isEnterprise() || how.wepKeys != null && how.wepKeys[0] != null)) {
            return null;
        }
        PatternMatcher name = wanted.ssidPatternMatcher;
        String path = name == null || name.getPath() == null ? "" : name.getPath();
        String kind = "any";
        if (!path.isEmpty() && !path.equals(".*") && !path.equals("*")) {
            switch (name.getType()) {
                case PatternMatcher.PATTERN_LITERAL: kind = "exact"; break;
                case PatternMatcher.PATTERN_PREFIX: kind = "prefix"; break;
                case PatternMatcher.PATTERN_SUFFIX: kind = "suffix"; break;
                default:
                    // The one pattern apps write themselves: a beginning and ".*".
                    if (!path.endsWith(".*") || path.indexOf('*') != path.length() - 1 || path.indexOf('.') != path.length() - 2 || path.indexOf('\\') >= 0) {
                        return null;
                    }
                    kind = "prefix";
                    path = path.substring(0, path.length() - 2);
            }
        }
        String address = "-";
        if (wanted.bssidPatternMatcher != null && MacAddress.BROADCAST_ADDRESS.equals(wanted.bssidPatternMatcher.second)) {
            address = wanted.bssidPatternMatcher.first.toString();
        }
        if (kind.equals("any") && address.equals("-")) {
            return null;
        }
        return "join " + kind + " " + (kind.equals("any") ? "-" : hex(path.getBytes(StandardCharsets.UTF_8))) + " " + address
                + secret(how == null ? null : how.preSharedKey, how != null && how.isSecurityType(WifiConfiguration.SECURITY_TYPE_SAE)
                        && !how.isSecurityType(WifiConfiguration.SECURITY_TYPE_PSK));
    }

    /** The same for a WifiConfiguration of an app from before API 29. */
    static String request(WifiConfiguration wanted) {
        String name = wanted.SSID;
        if (name == null || name.length() < 3 || wanted.isEnterprise() || wanted.wepKeys != null && wanted.wepKeys[0] != null) {
            return null;
        }
        String bytes = name.startsWith("\"") && name.endsWith("\"") ? hex(name.substring(1, name.length() - 1).getBytes(StandardCharsets.UTF_8)) : name;
        return "join exact " + bytes + " -" + secret(wanted.preSharedKey, false);
    }

    /** Asks the user and connects the PC, off the caller's thread; null fails, as what the PC cannot look for. */
    static void join(final String request, final Join listener) {
        worker().post(new Runnable() {
            @Override
            public void run() {
                joining = true;
                String answer = "failed";
                try {
                    if (request != null) {
                        answer = exchange(request);
                    }
                } finally {
                    joining = false;
                }
                synchronized (LOCK) {
                    asked = -FRESH_MILLIS;
                }
                boolean done = answer.startsWith("joined ");
                HostLog.record("wifi.join " + (done ? "joined" : answer));
                if (!done) {
                    listener.failed();
                    return;
                }
                synchronized (LOCK) {
                    joined = listener;
                }
                HostNetwork.look();
                listener.joined();
                worker().postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        synchronized (LOCK) {
                            if (joined != listener) {
                                return;
                            }
                        }
                        if (exchange("joined").equals("no")) {
                            leave(listener);
                            listener.lost();
                        } else {
                            worker().postDelayed(this, LOOK_MILLIS);
                        }
                    }
                }, LOOK_MILLIS);
            }
        });
    }

    /** The app needs that network no more: the PC goes back to its own. */
    static void leave(final Join listener) {
        synchronized (LOCK) {
            if (listener == null || joined != listener) {
                return;
            }
            joined = null;
        }
        worker().post(new Runnable() {
            @Override
            public void run() {
                exchange("leave");
                synchronized (LOCK) {
                    asked = -FRESH_MILLIS;
                }
                HostNetwork.look();
            }
        });
    }
}
