// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.net.DhcpInfo;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.RouteInfo;
import android.net.wifi.IWifiManager;
import android.net.wifi.SupplicantState;
import android.net.wifi.WifiConfiguration;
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
 * sockets have. Its name, scans and their results are the PC's own
 * ({@link HostWifi}), for an app its user allows the location; any other gets
 * WifiManager.UNKNOWN_SSID and empty lists, as on Android. An app from before
 * API 29 may also join a network it names; the user is asked. Wi-Fi and multicast locks
 * are accepted and kept per binder, as the service keeps them; they hold
 * nothing awake here.
 */
final class HostWifiManager extends IWifiManager.Default {
    static final String DESCRIPTOR = "android.net.wifi.IWifiManager";
    static final String SERVICE = "wifi";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final Set<IBinder> wifiLocks = new HashSet<>();
    private final Set<IBinder> multicastLocks = new HashSet<>();
    private final java.util.List<android.net.wifi.IScanResultsCallback> scans = new java.util.ArrayList<>();
    /** The networks an app from before API 29 added, by their number. */
    private final java.util.Map<Integer, WifiConfiguration> added = new java.util.TreeMap<>();
    private int numbers;
    private int current = -1;
    private HostWifi.Join joined;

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
            HostWifi.Entry on = HostWifi.connection();
            if (on != null) {
                info.setSSID(android.net.wifi.WifiSsid.fromBytes(on.ssid));
                info.setBSSID(on.bssid);
                info.setRssi(on.level);
                info.setFrequency(on.frequency);
                info.setCurrentSecurityType(on.type());
                synchronized (added) {
                    info.setNetworkId(current >= 0 ? current : 0);
                }
            }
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
        boolean started = HostWifi.scan(new Runnable() {
            @Override
            public void run() {
                HostBroadcasts.deliver(new android.content.Intent(WifiManager.SCAN_RESULTS_AVAILABLE_ACTION)
                        .putExtra(WifiManager.EXTRA_RESULTS_UPDATED, true), null, null, null, 0, null, null);
                java.util.List<android.net.wifi.IScanResultsCallback> told;
                synchronized (scans) {
                    told = new java.util.ArrayList<>(scans);
                }
                for (android.net.wifi.IScanResultsCallback one : told) {
                    try {
                        one.onScanResultsAvailable();
                    } catch (android.os.RemoteException e) {
                        HostLog.record("wifi.scan callback " + e);
                    }
                }
            }
        });
        HostLog.record("wifi.startScan " + started);
        return started;
    }

    @Override
    public void registerScanResultsCallback(android.net.wifi.IScanResultsCallback callback) {
        synchronized (scans) {
            scans.add(callback);
        }
    }

    @Override
    public void unregisterScanResultsCallback(android.net.wifi.IScanResultsCallback callback) {
        synchronized (scans) {
            for (java.util.Iterator<android.net.wifi.IScanResultsCallback> i = scans.iterator(); i.hasNext();) {
                if (i.next().asBinder() == callback.asBinder()) {
                    i.remove();
                }
            }
        }
    }

    @Override
    public com.android.wifi.x.com.android.modules.utils.ParceledListSlice getScanResults(String callingPackage, String callingFeatureId) {
        return new com.android.wifi.x.com.android.modules.utils.ParceledListSlice<>(HostWifi.results());
    }

    // ---- Joining a network by its configuration: only for an app from before API 29, as on Android.

    @Override
    public int addOrUpdateNetwork(WifiConfiguration config, String packageName, Bundle extras) {
        if (!HostWifi.old() || config == null || HostWifi.request(config) == null) {
            return -1;
        }
        synchronized (added) {
            int id = added.containsKey(config.networkId) ? config.networkId : ++numbers;
            WifiConfiguration kept = new WifiConfiguration(config);
            kept.networkId = id;
            added.put(id, kept);
            return id;
        }
    }

    @Override
    public boolean enableNetwork(final int netId, boolean disableOthers, String packageName) {
        WifiConfiguration wanted;
        synchronized (added) {
            wanted = HostWifi.old() ? added.get(netId) : null;
        }
        if (wanted == null) {
            return false;
        }
        if (!disableOthers) {
            return true;
        }
        HostWifi.join(HostWifi.request(wanted), new HostWifi.Join() {
            @Override
            public void joined() {
                synchronized (added) {
                    joined = this;
                    current = netId;
                }
                HostBroadcasts.sticky(networkState());
            }

            @Override
            public void failed() {
                HostBroadcasts.deliver(new android.content.Intent(WifiManager.SUPPLICANT_STATE_CHANGED_ACTION)
                        .putExtra(WifiManager.EXTRA_NEW_STATE, (android.os.Parcelable) SupplicantState.DISCONNECTED), null, null, null, 0, null, null);
            }

            @Override
            public void lost() {
                synchronized (added) {
                    if (joined == this) {
                        joined = null;
                        current = -1;
                    }
                }
                HostBroadcasts.sticky(networkState());
            }
        });
        return true;
    }

    private void back() {
        HostWifi.Join from;
        synchronized (added) {
            from = joined;
            joined = null;
            current = -1;
        }
        HostWifi.leave(from);
    }

    @Override
    public boolean disconnect(String packageName) {
        if (!HostWifi.old()) {
            return false;
        }
        back();
        return true;
    }

    @Override
    public boolean disableNetwork(int netId, String packageName) {
        boolean known;
        boolean on;
        synchronized (added) {
            known = added.containsKey(netId);
            on = current == netId;
        }
        if (on) {
            back();
        }
        return known;
    }

    @Override
    public boolean removeNetwork(int netId, String packageName) {
        boolean known = disableNetwork(netId, packageName);
        synchronized (added) {
            added.remove(netId);
        }
        return known;
    }

    @Override
    public boolean reconnect(String packageName) {
        return HostWifi.old();
    }

    @Override
    public boolean reassociate(String packageName) {
        return HostWifi.old();
    }

    @Override
    public com.android.wifi.x.com.android.modules.utils.ParceledListSlice getConfiguredNetworks(String packageName, String featureId, boolean callerNetworksOnly) {
        synchronized (added) {
            return new com.android.wifi.x.com.android.modules.utils.ParceledListSlice<>(new java.util.ArrayList<>(added.values()));
        }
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
