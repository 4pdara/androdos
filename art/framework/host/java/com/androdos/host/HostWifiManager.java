// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.net.wifi.IWifiManager;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.WorkSource;

import java.util.HashSet;
import java.util.Set;

/**
 * Host side of {@code IWifiManager} ({@code wifi}): with it, and the
 * {@code android.hardware.wifi} feature ({@link HostPackageManager}),
 * {@code getSystemService(WIFI_SERVICE)} is a WifiManager (ConnectBot's
 * terminal service stopped at start without one, matrix run 49369399500).
 * The app's network is Windows' own and the host has no Wi-Fi radio of the
 * app's to control: it answers as WifiServiceImpl does on a device whose Wi-Fi
 * is turned off: state disabled, no connection (the WifiInfo of no network),
 * no scan results and no configured networks (the manager's empty lists), no
 * scan started. Wi-Fi and multicast locks are accepted and kept per binder, as
 * the service keeps them; they hold nothing awake here.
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
        return WifiManager.WIFI_STATE_DISABLED;
    }

    @Override
    public WifiInfo getConnectionInfo(String callingPackage, String callingFeatureId) {
        return new WifiInfo.Builder().build();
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
}
