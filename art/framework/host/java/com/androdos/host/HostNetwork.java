// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.net.ConnectivityManager;
import android.net.IpPrefix;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkInfo;
import android.net.RouteInfo;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.util.ArrayList;
import java.util.List;

/**
 * The PC's network as the device's: one network, up while Windows has a
 * connection and the app may use it (run-app --internet), under the name the
 * app's interfaces already have (wlan0, os_more.cpp). It is a Wi-Fi network
 * whatever the PC's own connection is, as an emulator's is: apps ask for Wi-Fi
 * before a large download, and know no cable. Whether the internet is behind
 * it, whether it is metered and whether it changed, Windows says
 * (art/windows/java/framework_network.cpp).
 */
final class HostNetwork {
    static final int CONNECTED = 1;
    static final int INTERNET = 2;
    static final int PORTAL = 4;
    static final int METERED = 8;
    static final int ROAMING = 16;

    /** The first network id ConnectivityService gives; connectivity_host.cpp knows it too. */
    static final int NET_ID = 100;
    static final String INTERFACE = "wlan0";

    /** Windows tells of a change; this often at least it is asked, where it does not. */
    private static final int ASK_MILLIS = 5000;
    /** A change comes as several events: they are one. */
    private static final int SETTLE_MILLIS = 150;

    interface Listener {
        void changed(State before, State now);
    }

    /** One answer of Windows; never changed after it was made. */
    static final class State {
        final int flags;
        private final LinkProperties link;

        State(int flags, LinkProperties link) {
            this.flags = flags;
            this.link = link;
        }

        boolean connected() {
            return (flags & CONNECTED) != 0;
        }

        boolean metered() {
            return (flags & METERED) != 0;
        }

        LinkProperties link() {
            return new LinkProperties(link);
        }

        NetworkCapabilities capabilities() {
            NetworkCapabilities.Builder b = new NetworkCapabilities.Builder()
                    .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_RESTRICTED)
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_TRUSTED)
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_CONGESTED)
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_SUSPENDED)
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_FOREGROUND)
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VCN_MANAGED)
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_BANDWIDTH_CONSTRAINED);
            if ((flags & INTERNET) != 0) {
                b.addCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED);
            }
            if ((flags & PORTAL) != 0) {
                b.addCapability(NetworkCapabilities.NET_CAPABILITY_CAPTIVE_PORTAL);
            }
            if (!metered()) {
                b.addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED);
            }
            if ((flags & ROAMING) == 0) {
                b.addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_ROAMING);
            }
            return b.build();
        }

        /** The Wi-Fi network's; also when there is none, as getNetworkInfo(TYPE_WIFI) tells of it. */
        NetworkInfo info() {
            NetworkInfo info = new NetworkInfo(ConnectivityManager.TYPE_WIFI, 0, "WIFI", "");
            info.setDetailedState(connected() ? NetworkInfo.DetailedState.CONNECTED : NetworkInfo.DetailedState.DISCONNECTED, null, null);
            info.setIsAvailable(connected());
            info.setRoaming((flags & ROAMING) != 0);
            return info;
        }

        boolean same(State other) {
            return flags == other.flags && link.equals(other.link);
        }
    }

    private static final Object LOCK = new Object();
    private static final List<Listener> listeners = new ArrayList<>();
    private static State state;
    private static Thread watch;
    private static volatile boolean stopped;

    private HostNetwork() {}

    static Network network() {
        return new Network(NET_ID);
    }

    /** The state now; the first question starts the watch that keeps it true. */
    static State now() {
        synchronized (LOCK) {
            if (state == null) {
                state = ask();
                HostLog.record("network " + (state.connected() ? "connected" : "none") + " state=" + state.flags);
                if (stopped) {
                    return state;
                }
                startWatch();
            }
            return state;
        }
    }

    /** Begins the watch, and does not wait for its first look: an app that only listens is told of what changes too. */
    static void begin() {
        synchronized (LOCK) {
            if (state == null && !stopped) {
                startWatch();
            }
        }
    }

    /** With LOCK held. */
    private static void startWatch() {
        if (watch != null) {
            return;
        }
        watch = new Thread(new Runnable() {
            @Override
            public void run() {
                now();
                watch();
            }
        }, "AndroDos network");
        watch.setDaemon(true);
        watch.start();
    }

    static void listen(Listener listener) {
        synchronized (LOCK) {
            listeners.add(listener);
        }
    }

    private static void watch() {
        while (!stopped) {
            await(ASK_MILLIS);
            if (!stopped) {
                HostBattery.check();
                check();
            }
        }
    }

    /** Before the runtime is destroyed: a thread that returned from {@link #await} later would find it gone. */
    static void stop() {
        Thread running;
        synchronized (LOCK) {
            stopped = true;
            running = watch;
        }
        if (running == null) {
            return;
        }
        wake();
        running.interrupt();
        try {
            running.join(5000);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    /** The PC's network may have just changed: looks at once, on the caller's thread. */
    static void look() {
        now();
        check();
    }

    private static synchronized void check() {
        State next = ask();
        if (next.same(now())) {
            return;
        }
        try {
            Thread.sleep(SETTLE_MILLIS);
        } catch (InterruptedException e) {
            return;
        }
        State before;
        Listener[] told;
        next = ask();
        synchronized (LOCK) {
            before = state;
            if (next.same(before)) {
                return;
            }
            state = next;
            told = listeners.toArray(new Listener[0]);
        }
        HostLog.record("network " + (next.connected() ? "connected" : "none") + " state=" + next.flags);
        for (Listener listener : told) {
            listener.changed(before, next);
        }
    }

    private static State ask() {
        byte[][] gateways = new byte[4][];
        byte[][] servers = new byte[4][];
        int flags = read(gateways, servers);
        LinkProperties link = new LinkProperties();
        if ((flags & CONNECTED) == 0) {
            return new State(0, link);
        }
        link.setInterfaceName(INTERFACE);
        try {
            NetworkInterface own = NetworkInterface.getByName(INTERFACE);
            if (own != null) {
                link.setMtu(own.getMTU());
                for (InterfaceAddress address : own.getInterfaceAddresses()) {
                    link.addLinkAddress(new LinkAddress(address.getAddress(), address.getNetworkPrefixLength()));
                }
            }
            for (byte[] server : servers) {
                if (server != null) {
                    link.addDnsServer(InetAddress.getByAddress(server));
                }
            }
            for (byte[] gateway : gateways) {
                if (gateway != null) {
                    InetAddress by = InetAddress.getByAddress(gateway);
                    InetAddress any = InetAddress.getByAddress(new byte[by instanceof Inet4Address ? 4 : 16]);
                    link.addRoute(new RouteInfo(new IpPrefix(any, 0), by, INTERFACE, RouteInfo.RTN_UNICAST));
                }
            }
        } catch (java.io.IOException | IllegalArgumentException e) {
            // An adapter that goes while it is asked about: the watch asks again.
            HostLog.record("network addresses " + e.getClass().getSimpleName());
        }
        link.setHttpProxy(HostProxy.now());
        return new State(flags, link);
    }

    private static native int read(byte[][] gateways, byte[][] servers);

    private static native void await(int millis);

    private static native void wake();

    /** The PC's battery (HostBattery). */
    static native int power();
}
