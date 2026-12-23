// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.net.DhcpInfo;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.RouteInfo;
import android.net.wifi.IWifiManager;
import android.net.wifi.SupplicantState;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.WorkSource;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.util.HashSet;
import java.util.Set;

/**
 * Host side of {@code IWifiManager} ({@code wifi}): with it, and the
 * {@code android.hardware.wifi} feature ({@link HostPackageManager}),
 * {@code getSystemService(WIFI_SERVICE)} is a WifiManager (ConnectBot's
 * terminal service stopped at start without one, matrix run 49369399500).
 * The app's network is the PC's ({@link HostNetwork}), a Wi-Fi network to the
 * app: while there is one, Wi-Fi is on and connected, with the address the app's
 * sockets have and no name of the network (WifiManager.UNKNOWN_SSID, what
 * Android tells an app without the location permission). There is no radio of
 * the app's to control: no scan is started, and there are no scan results or
 * configured networks (the manager's empty lists). Wi-Fi and multicast locks
 * are accepted and kept per binder, as the service keeps them; they hold
 * nothing awake here.
 */
final class HostWifiManager extends IWifiManager.Default {
    static final String DESCRIPTOR = "android.net.wifi.IWifiManager";
    static final String SERVICE = "wifi";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final Set<IBinder> wifiLocks = new HashSet<>();
    private final Set<IBinder> multicastLocks = new HashSet<>();

    HostWifiManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public int getWifiEnabledState() {
        return HostNetwork.now().connected() ? WifiManager.WIFI_STATE_ENABLED : WifiManager.WIFI_STATE_DISABLED;
    }

    @Override
    public WifiInfo getConnectionInfo(String callingPackage, String callingFeatureId) {
        HostNetwork.State now = HostNetwork.now();
        WifiInfo info = new WifiInfo.Builder().build();
        if (now.connected()) {
            info.setSupplicantState(SupplicantState.COMPLETED);
            info.setInetAddress(address(now));
            info.setMeteredHint(now.metered());
        }
        return info;
    }

    private static Inet4Address address(HostNetwork.State state) {
        for (LinkAddress own : state.link().getLinkAddresses()) {
            if (own.getAddress() instanceof Inet4Address) {
                return (Inet4Address) own.getAddress();
            }
        }
        return null;
    }

    /** As WifiManager's integers hold an IPv4 address: the first byte lowest. */
    private static int number(Inet4Address address) {
        byte[] b = address.getAddress();
        return (b[0] & 0xff) | (b[1] & 0xff) << 8 | (b[2] & 0xff) << 16 | (b[3] & 0xff) << 24;
    }

    @Override
    public Network getCurrentNetwork() {
        return HostNetwork.now().connected() ? HostNetwork.network() : null;
    }

    @Override
    public DhcpInfo getDhcpInfo(String packageName) {
        DhcpInfo info = new DhcpInfo();
        HostNetwork.State now = HostNetwork.now();
        Inet4Address own = now.connected() ? address(now) : null;
        if (own == null) {
            return info;
        }
        LinkProperties link = now.link();
        info.ipAddress = number(own);
        for (RouteInfo route : link.getRoutes()) {
            if (route.isDefaultRoute() && route.getGateway() instanceof Inet4Address) {
                info.gateway = number((Inet4Address) route.getGateway());
                info.serverAddress = info.gateway;
                break;
            }
        }
        int servers = 0;
        for (InetAddress server : link.getDnsServers()) {
            if (server instanceof Inet4Address && servers < 2) {
                int value = number((Inet4Address) server);
                if (servers++ == 0) {
                    info.dns1 = value;
                } else {
                    info.dns2 = value;
                }
            }
        }
        return info;
    }

    @Override
    public boolean startScan(String callingPackage, String callingFeatureId) {
        return false;
    }

    @Override
    public boolean isScanAlwaysAvailable() {
        return false;
    }

    @Override
    public boolean acquireWifiLock(IBinder lock, int lockType, String tag, WorkSource ws, String packageName, Bundle extras) {
        synchronized (wifiLocks) {
            wifiLocks.add(lock);
        }
        HostLog.record("wifi.acquireWifiLock " + tag);
        return true;
    }

    @Override
    public void updateWifiLockWorkSource(IBinder lock, WorkSource ws, String packageName, Bundle extras) {
    }

    @Override
    public boolean releaseWifiLock(IBinder lock) {
        synchronized (wifiLocks) {
            return wifiLocks.remove(lock);
        }
    }

    @Override
    public boolean isMulticastEnabled() {
        synchronized (multicastLocks) {
            return !multicastLocks.isEmpty();
        }
    }

    @Override
    public void acquireMulticastLock(IBinder lock, String tag, String packageName, String attributionTag) {
        synchronized (multicastLocks) {
            multicastLocks.add(lock);
        }
    }

    @Override
    public void releaseMulticastLock(IBinder lock, String tag) {
        synchronized (multicastLocks) {
            multicastLocks.remove(lock);
        }
    }

    // What ConnectivityService's and WifiService's sticky broadcasts say (HostBroadcasts).

    static android.content.Intent wifiState() {
        return new android.content.Intent(WifiManager.WIFI_STATE_CHANGED_ACTION)
                .putExtra(WifiManager.EXTRA_WIFI_STATE, WifiManager.WIFI_STATE_ENABLED)
                .putExtra(WifiManager.EXTRA_PREVIOUS_WIFI_STATE, WifiManager.WIFI_STATE_ENABLED);
    }

    static android.content.Intent networkState() {
        return new android.content.Intent(WifiManager.NETWORK_STATE_CHANGED_ACTION)
                .putExtra(WifiManager.EXTRA_NETWORK_INFO, HostNetwork.now().info());
    }

    // Lists a device answers empty, never null.

    @Override
    public com.android.wifi.x.com.android.modules.utils.ParceledListSlice<android.net.wifi.WifiNetworkSuggestion> getNetworkSuggestions(String packageName) {
        return com.android.wifi.x.com.android.modules.utils.ParceledListSlice.emptyList();
    }

    @Override
    public com.android.wifi.x.com.android.modules.utils.ParceledListSlice<android.net.wifi.hotspot2.PasspointConfiguration> getPasspointConfigurations(String packageName) {
        return com.android.wifi.x.com.android.modules.utils.ParceledListSlice.emptyList();
    }
}
