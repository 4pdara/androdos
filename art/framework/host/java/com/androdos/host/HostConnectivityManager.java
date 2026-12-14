// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.net.ConnectivityManager;
import android.net.IConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkInfo;
import android.net.NetworkRequest;
import android.os.Binder;
import android.os.IBinder;
import android.os.Messenger;

import java.util.concurrent.atomic.AtomicInteger;

/**
 * Host side of {@code IConnectivityManager} ({@code connectivity}), which
 * {@link ConnectivityManager} needs (without it the manager is null: Read You,
 * Delta Chat, Wikipedia, Tasks and Librera failed at start). Its process-binding
 * calls go to the original framework-connectivity JNI (NetworkUtils, built by
 * scripts/connectivity-windows-build.py), which binds to no network but the
 * default, as netd does for a network it does not know. The host does not yet learn from
 * the engine whether the app's AppContainer has the internetClient
 * capability, so it reports what ConnectivityService reports on a device with
 * no default network: no active network, no network information, no
 * capabilities; network requests and callbacks are accepted and kept
 * (NetworkRequest ids as ConnectivityService assigns them) and never see a
 * network become available. Sockets are not affected by this: an app granted
 * network access (run-app --internet) still reaches the network through the
 * AppContainer; only what ConnectivityManager says is "offline". Reporting the
 * capability is the next step.
 */
final class HostConnectivityManager extends IConnectivityManager.Default {
    static final String DESCRIPTOR = "android.net.IConnectivityManager";
    static final String SERVICE = "connectivity";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final AtomicInteger nextRequestId = new AtomicInteger(1);

    HostConnectivityManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public Network getActiveNetwork() {
        HostLog.record("connectivity.getActiveNetwork none");
        return null;
    }

    @Override
    public Network getActiveNetworkForUid(int uid, boolean ignoreBlocked) {
        return null;
    }

    @Override
    public NetworkInfo getActiveNetworkInfo() {
        return null;
    }

    @Override
    public NetworkInfo getActiveNetworkInfoForUid(int uid, boolean ignoreBlocked) {
        return null;
    }

    @Override
    public NetworkInfo getNetworkInfo(int networkType) {
        return null;
    }

    @Override
    public NetworkInfo[] getAllNetworkInfo() {
        return new NetworkInfo[0];
    }

    @Override
    public Network getNetworkForType(int networkType) {
        return null;
    }

    @Override
    public Network[] getAllNetworks() {
        return new Network[0];
    }

    @Override
    public NetworkCapabilities[] getDefaultNetworkCapabilitiesForUser(int userId, String callingPackageName, String callingAttributionTag) {
        return new NetworkCapabilities[0];
    }

    @Override
    public LinkProperties getLinkProperties(Network network) {
        return null;
    }

    @Override
    public NetworkCapabilities getNetworkCapabilities(Network network, String callingPackageName, String callingAttributionTag) {
        return null;
    }

    @Override
    public boolean isActiveNetworkMetered() {
        // ConnectivityService answers true when there is no active network.
        return true;
    }

    private NetworkRequest request(NetworkCapabilities capabilities, int legacyType, NetworkRequest.Type type) {
        NetworkCapabilities nc = capabilities != null ? new NetworkCapabilities(capabilities) : new NetworkCapabilities();
        NetworkRequest request = new NetworkRequest(nc, legacyType, nextRequestId.getAndIncrement(), type);
        HostLog.record("connectivity.request " + type + " " + request.requestId);
        return request;
    }

    @Override
    public NetworkRequest requestNetwork(int asUid, NetworkCapabilities networkCapabilities, int reqType, Messenger messenger, int timeoutSec,
            IBinder binder, int legacy, int callbackFlags, String callingPackageName, String callingAttributionTag, int declaredMethodsFlag) {
        NetworkRequest.Type[] types = NetworkRequest.Type.values();
        return request(networkCapabilities, legacy, reqType >= 0 && reqType < types.length ? types[reqType] : NetworkRequest.Type.REQUEST);
    }

    @Override
    public NetworkRequest listenForNetwork(NetworkCapabilities networkCapabilities, Messenger messenger, IBinder binder, int callbackFlags,
            String callingPackageName, String callingAttributionTag, int declaredMethodsFlag) {
        return request(networkCapabilities, ConnectivityManager.TYPE_NONE, NetworkRequest.Type.LISTEN);
    }

    @Override
    public void releaseNetworkRequest(NetworkRequest networkRequest) {}

    @Override
    public int getRestrictBackgroundStatusByCaller() {
        return ConnectivityManager.RESTRICT_BACKGROUND_STATUS_DISABLED;
    }
}
