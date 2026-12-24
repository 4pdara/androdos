// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.PendingIntent;
import android.content.Intent;
import android.net.ConnectivityManager;
import android.net.IConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkInfo;
import android.net.NetworkRequest;
import android.os.Binder;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Message;
import android.os.Messenger;
import android.os.RemoteException;

import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Host side of {@code IConnectivityManager} ({@code connectivity}), which
 * {@link ConnectivityManager} needs (without it the manager is null: Read You,
 * Delta Chat, Wikipedia, Tasks and Librera failed at start). Its process-binding
 * calls go to the original framework-connectivity JNI (NetworkUtils, built by
 * scripts/connectivity-windows-build.py).
 *
 * The device has one network, the PC's ({@link HostNetwork}), or none: when
 * Windows is offline or the app may not use the network. Requests and callbacks
 * are answered as ConnectivityService answers them, by whether that network
 * satisfies the request (NetworkRequest.canBeSatisfiedBy): available, its
 * capabilities or addresses changed, lost, or unavailable once the request's
 * time is over. A request for another network (cellular, a VPN) waits, as on a
 * device that has none.
 */
final class HostConnectivityManager extends IConnectivityManager.Default implements HostNetwork.Listener {
    static final String DESCRIPTOR = "android.net.IConnectivityManager";
    static final String SERVICE = "connectivity";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final AtomicInteger nextRequestId = new AtomicInteger(1);
    private final List<Waiting> waiting = new ArrayList<>();
    private Handler timeouts;

    /** One request or callback of the app. */
    private static final class Waiting {
        final NetworkRequest request;
        final Messenger messenger;
        final PendingIntent intent;
        boolean has;

        Waiting(NetworkRequest request, Messenger messenger, PendingIntent intent) {
            this.request = request;
            this.messenger = messenger;
            this.intent = intent;
        }

        /** For a Wi-Fi network the app described (WifiNetworkSpecifier): the PC joins it when its user says so. */
        HostWifi.Join wifi;

        boolean satisfied(HostNetwork.State state) {
            return state.connected() && (request.type == NetworkRequest.Type.TRACK_DEFAULT
                    || request.type == NetworkRequest.Type.TRACK_SYSTEM_DEFAULT || request.canBeSatisfiedBy(state.capabilities()));
        }
    }

    HostConnectivityManager() {
        binder.attachInterface(this, DESCRIPTOR);
        HostNetwork.listen(this);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    /** The sticky CONNECTIVITY_ACTION broadcast, as ConnectivityService makes it. */
    static Intent state() {
        HostNetwork.State now = HostNetwork.now();
        Intent intent = new Intent(ConnectivityManager.CONNECTIVITY_ACTION);
        intent.putExtra(ConnectivityManager.EXTRA_NETWORK_INFO, now.info());
        intent.putExtra(ConnectivityManager.EXTRA_NETWORK_TYPE, ConnectivityManager.TYPE_WIFI);
        if (!now.connected()) {
            intent.putExtra(ConnectivityManager.EXTRA_NO_CONNECTIVITY, true);
        }
        intent.putExtra("inetCondition", (now.flags & HostNetwork.INTERNET) != 0 ? 100 : 0);
        return intent;
    }

    private static boolean known(Network network) {
        return network != null && network.getNetId() == HostNetwork.NET_ID && HostNetwork.now().connected();
    }

    @Override
    public Network getActiveNetwork() {
        return HostNetwork.now().connected() ? HostNetwork.network() : null;
    }

    @Override
    public Network getActiveNetworkForUid(int uid, boolean ignoreBlocked) {
        return getActiveNetwork();
    }

    @Override
    public NetworkInfo getActiveNetworkInfo() {
        HostNetwork.State now = HostNetwork.now();
        return now.connected() ? now.info() : null;
    }

    @Override
    public NetworkInfo getActiveNetworkInfoForUid(int uid, boolean ignoreBlocked) {
        return getActiveNetworkInfo();
    }

    @Override
    public NetworkInfo getNetworkInfo(int networkType) {
        // Null is what a device answers for a kind of network it cannot have.
        return networkType == ConnectivityManager.TYPE_WIFI ? HostNetwork.now().info() : null;
    }

    @Override
    public NetworkInfo getNetworkInfoForUid(Network network, int uid, boolean ignoreBlocked) {
        return known(network) ? HostNetwork.now().info() : null;
    }

    @Override
    public NetworkInfo[] getAllNetworkInfo() {
        return new NetworkInfo[] {HostNetwork.now().info()};
    }

    @Override
    public boolean isNetworkSupported(int networkType) {
        return networkType == ConnectivityManager.TYPE_WIFI;
    }

    @Override
    public Network getNetworkForType(int networkType) {
        return networkType == ConnectivityManager.TYPE_WIFI ? getActiveNetwork() : null;
    }

    @Override
    public Network[] getAllNetworks() {
        Network active = getActiveNetwork();
        return active == null ? new Network[0] : new Network[] {active};
    }

    @Override
    public NetworkCapabilities[] getDefaultNetworkCapabilitiesForUser(int userId, String callingPackageName, String callingAttributionTag) {
        HostNetwork.State now = HostNetwork.now();
        return now.connected() ? new NetworkCapabilities[] {now.capabilities()} : new NetworkCapabilities[0];
    }

    @Override
    public LinkProperties getActiveLinkProperties() {
        HostNetwork.State now = HostNetwork.now();
        return now.connected() ? now.link() : null;
    }

    @Override
    public LinkProperties getLinkPropertiesForType(int networkType) {
        return networkType == ConnectivityManager.TYPE_WIFI ? getActiveLinkProperties() : null;
    }

    @Override
    public LinkProperties getLinkProperties(Network network) {
        return known(network) ? getActiveLinkProperties() : null;
    }

    @Override
    public NetworkCapabilities getNetworkCapabilities(Network network, String callingPackageName, String callingAttributionTag) {
        return known(network) ? HostNetwork.now().capabilities() : null;
    }

    @Override
    public boolean isActiveNetworkMetered() {
        // ConnectivityService answers true when there is no active network.
        HostNetwork.State now = HostNetwork.now();
        return !now.connected() || now.metered();
    }

    @Override
    public boolean isDefaultNetworkActive() {
        return HostNetwork.now().connected();
    }

    @Override
    public NetworkRequest getDefaultRequest() {
        return new NetworkRequest(internet(), ConnectivityManager.TYPE_NONE, 0, NetworkRequest.Type.REQUEST);
    }

    private static NetworkCapabilities internet() {
        return new NetworkCapabilities.Builder().addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET).build();
    }

    private NetworkRequest add(NetworkCapabilities capabilities, int legacyType, NetworkRequest.Type type, Messenger messenger,
            PendingIntent intent, int timeoutMillis) {
        // A callback for the default network names no capabilities: its request is the default one.
        NetworkCapabilities nc = capabilities != null ? new NetworkCapabilities(capabilities) : internet();
        final Waiting added = new Waiting(new NetworkRequest(nc, legacyType, nextRequestId.getAndIncrement(), type), messenger, intent);
        HostNetwork.State now = HostNetwork.now();
        synchronized (waiting) {
            waiting.add(added);
            tell(added, now, now);
            if (!added.has && timeoutMillis > 0) {
                if (timeouts == null) {
                    HandlerThread thread = new HandlerThread("AndroDos network requests");
                    thread.setDaemon(true);
                    thread.start();
                    timeouts = new Handler(thread.getLooper());
                }
                timeouts.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        expired(added);
                    }
                }, timeoutMillis);
            }
        }
        if (nc.getNetworkSpecifier() instanceof android.net.wifi.WifiNetworkSpecifier && type == NetworkRequest.Type.REQUEST && messenger != null) {
            joinWifi(added, (android.net.wifi.WifiNetworkSpecifier) nc.getNetworkSpecifier());
        }
        HostLog.record("connectivity.request " + type + " " + added.request.requestId + (added.has ? " available" : " waits"));
        return added.request;
    }

    /** What WifiNetworkFactory does for a specifier: a question to the user, then the network, or that there is none. */
    private void joinWifi(final Waiting request, android.net.wifi.WifiNetworkSpecifier wanted) {
        request.wifi = new HostWifi.Join() {
            @Override
            public void joined() {
                boolean wants;
                synchronized (waiting) {
                    wants = waiting.contains(request);
                    if (wants) {
                        request.has = true;
                        send(request, ConnectivityManager.CALLBACK_AVAILABLE, HostNetwork.now());
                    }
                }
                if (!wants) {
                    HostWifi.leave(this);
                }
            }

            @Override
            public void failed() {
                expired(request);
            }

            @Override
            public void lost() {
                synchronized (waiting) {
                    if (waiting.contains(request) && request.has) {
                        request.has = false;
                        send(request, ConnectivityManager.CALLBACK_LOST, null);
                    }
                }
            }
        };
        HostWifi.join(HostWifi.request(wanted), request.wifi);
    }

    private void expired(Waiting request) {
        synchronized (waiting) {
            if (!request.has && waiting.remove(request)) {
                send(request, ConnectivityManager.CALLBACK_UNAVAIL, null);
            }
        }
    }

    @Override
    public void changed(HostNetwork.State before, HostNetwork.State now) {
        synchronized (waiting) {
            for (Waiting one : new ArrayList<>(waiting)) {
                tell(one, before, now);
            }
        }
        if (before.connected() != now.connected()) {
            HostBroadcasts.sticky(state());
        }
        HostProxy.changed(before.link().getHttpProxy(), now.link().getHttpProxy());
    }

    /** The app's own process asks when it starts (ActivityThread.handleBindApplication), and for every answer of android.net.Proxy. */
    @Override
    public android.net.ProxyInfo getProxyForNetwork(Network network) {
        HostNetwork.begin();  // from here on, a change of the proxy is told
        return network == null ? HostProxy.now() : known(network) ? HostNetwork.now().link().getHttpProxy() : null;
    }

    /** What the state now means to one request. */
    private void tell(Waiting one, HostNetwork.State before, HostNetwork.State now) {
        if (one.wifi != null) {
            if (one.has && before != now && !before.link().equals(now.link())) {
                send(one, ConnectivityManager.CALLBACK_IP_CHANGED, now);
            }
            return;
        }
        boolean satisfied = one.satisfied(now);
        if (satisfied && !one.has) {
            one.has = true;
            send(one, ConnectivityManager.CALLBACK_AVAILABLE, now);
        } else if (!satisfied && one.has) {
            one.has = false;
            send(one, ConnectivityManager.CALLBACK_LOST, null);
        } else if (satisfied && before != now) {
            if (before.flags != now.flags) {
                send(one, ConnectivityManager.CALLBACK_CAP_CHANGED, now);
            }
            if (!before.link().equals(now.link())) {
                send(one, ConnectivityManager.CALLBACK_IP_CHANGED, now);
            }
        }
    }

    /** ConnectivityService.callCallbackForRequest and sendPendingIntentForRequest. */
    private void send(Waiting one, int what, HostNetwork.State now) {
        try {
            if (one.intent != null) {
                if (what == ConnectivityManager.CALLBACK_AVAILABLE) {
                    Intent fill = new Intent();
                    fill.putExtra(ConnectivityManager.EXTRA_NETWORK, HostNetwork.network());
                    fill.putExtra(ConnectivityManager.EXTRA_NETWORK_REQUEST, one.request);
                    one.intent.send(android.app.ActivityThread.currentApplication(), 0, fill);
                }
                return;
            }
            if (one.messenger == null) {
                return;
            }
            Bundle data = new Bundle();
            data.putParcelable(NetworkRequest.class.getSimpleName(), new NetworkRequest(one.request));
            if (what != ConnectivityManager.CALLBACK_UNAVAIL) {
                data.putParcelable(Network.class.getSimpleName(), HostNetwork.network());
            }
            if (what == ConnectivityManager.CALLBACK_AVAILABLE || what == ConnectivityManager.CALLBACK_CAP_CHANGED) {
                data.putParcelable(NetworkCapabilities.class.getSimpleName(), now.capabilities());
            }
            if (what == ConnectivityManager.CALLBACK_AVAILABLE || what == ConnectivityManager.CALLBACK_IP_CHANGED) {
                data.putParcelable(LinkProperties.class.getSimpleName(), now.link());
            }
            Message message = Message.obtain();
            message.what = what;
            message.setData(data);
            one.messenger.send(message);
        } catch (RemoteException | PendingIntent.CanceledException e) {
            HostLog.record("connectivity.callback " + e.getClass().getSimpleName());
        }
    }

    private static NetworkRequest.Type type(int reqType) {
        NetworkRequest.Type[] types = NetworkRequest.Type.values();
        return reqType >= 0 && reqType < types.length ? types[reqType] : NetworkRequest.Type.REQUEST;
    }

    @Override
    public NetworkRequest requestNetwork(int asUid, NetworkCapabilities networkCapabilities, int reqType, Messenger messenger, int timeoutMs,
            IBinder binder, int legacy, int callbackFlags, String callingPackageName, String callingAttributionTag, int declaredMethodsFlag) {
        return add(networkCapabilities, legacy, type(reqType), messenger, null, timeoutMs);
    }

    @Override
    public NetworkRequest listenForNetwork(NetworkCapabilities networkCapabilities, Messenger messenger, IBinder binder, int callbackFlags,
            String callingPackageName, String callingAttributionTag, int declaredMethodsFlag) {
        return add(networkCapabilities, ConnectivityManager.TYPE_NONE, NetworkRequest.Type.LISTEN, messenger, null, 0);
    }

    @Override
    public NetworkRequest pendingRequestForNetwork(NetworkCapabilities networkCapabilities, PendingIntent operation,
            String callingPackageName, String callingAttributionTag) {
        releasePendingNetworkRequest(operation);
        return add(networkCapabilities, ConnectivityManager.TYPE_NONE, NetworkRequest.Type.REQUEST, null, operation, 0);
    }

    @Override
    public void pendingListenForNetwork(NetworkCapabilities networkCapabilities, PendingIntent operation,
            String callingPackageName, String callingAttributionTag) {
        releasePendingNetworkRequest(operation);
        add(networkCapabilities, ConnectivityManager.TYPE_NONE, NetworkRequest.Type.LISTEN, null, operation, 0);
    }

    @Override
    public void releasePendingNetworkRequest(PendingIntent operation) {
        synchronized (waiting) {
            for (Iterator<Waiting> i = waiting.iterator(); i.hasNext();) {
                if (operation.equals(i.next().intent)) {
                    i.remove();
                }
            }
        }
    }

    @Override
    public void releaseNetworkRequest(NetworkRequest networkRequest) {
        synchronized (waiting) {
            for (Iterator<Waiting> i = waiting.iterator(); i.hasNext();) {
                Waiting one = i.next();
                if (one.request.equals(networkRequest)) {
                    i.remove();
                    HostWifi.leave(one.wifi);
                }
            }
        }
    }

    @Override
    public int getRestrictBackgroundStatusByCaller() {
        return ConnectivityManager.RESTRICT_BACKGROUND_STATUS_DISABLED;
    }
}
