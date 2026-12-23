package com.androdos.resourcefixture;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkInfo;
import android.net.NetworkRequest;
import android.net.wifi.WifiManager;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * What the system tells the app of the network, in the ways apps ask before they
 * connect (Telegram shows a spinner and never connects when it hears "none"):
 * the questions, a callback for the default network, a request with a time
 * limit for one it cannot have, the sticky broadcast, and a socket bound to the
 * network. With network access all say connected; without it, none.
 */
final class ConnectivityProbe {
    private ConnectivityProbe() {}

    static String run(Context context, String host) {
        StringBuilder out = new StringBuilder();
        try {
            ConnectivityManager cm = (ConnectivityManager) context.getSystemService(Context.CONNECTIVITY_SERVICE);
            Network active = cm.getActiveNetwork();
            NetworkInfo info = cm.getActiveNetworkInfo();
            NetworkInfo wifi = cm.getNetworkInfo(ConnectivityManager.TYPE_WIFI);
            NetworkCapabilities caps = cm.getNetworkCapabilities(active);
            LinkProperties link = cm.getLinkProperties(active);
            out.append("active=").append(active != null).append(" info=").append(info != null && info.isConnected())
                    .append(" wifi=").append(wifi.getState()).append(" networks=").append(cm.getAllNetworks().length)
                    .append(" internet=").append(caps != null && caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET))
                    .append(" validated=").append(caps != null && caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED))
                    .append(" transport=").append(caps != null && caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI))
                    .append(" address=").append(link != null && !link.getLinkAddresses().isEmpty() && !link.getRoutes().isEmpty())
                    .append(" radio=").append(((WifiManager) context.getApplicationContext().getSystemService(Context.WIFI_SERVICE)).isWifiEnabled());

            final StringBuffer told = new StringBuffer();
            final CountDownLatch last = new CountDownLatch(1);
            ConnectivityManager.NetworkCallback all = new ConnectivityManager.NetworkCallback() {
                @Override public void onAvailable(Network network) { told.append("available,"); }
                @Override public void onCapabilitiesChanged(Network network, NetworkCapabilities c) { told.append("capabilities,"); }
                @Override public void onLinkPropertiesChanged(Network network, LinkProperties l) { told.append("link,"); }
                @Override public void onBlockedStatusChanged(Network network, boolean blocked) {
                    told.append(blocked ? "blocked" : "open");
                    last.countDown();
                }
            };
            cm.registerDefaultNetworkCallback(all);
            last.await(active != null ? 20 : 2, TimeUnit.SECONDS);
            out.append(" callback=").append(told.length() == 0 ? "none" : told.toString());
            cm.unregisterNetworkCallback(all);

            final CountDownLatch unavailable = new CountDownLatch(1);
            cm.requestNetwork(new NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_CELLULAR)
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET).build(), new ConnectivityManager.NetworkCallback() {
                @Override public void onUnavailable() { unavailable.countDown(); }
            }, 500);
            out.append(" cellular=").append(unavailable.await(20, TimeUnit.SECONDS) ? "unavailable" : "silent");

            final CountDownLatch received = new CountDownLatch(1);
            final StringBuffer heard = new StringBuffer();
            BroadcastReceiver receiver = new BroadcastReceiver() {
                @Override public void onReceive(Context c, Intent intent) {
                    heard.append(intent.getBooleanExtra(ConnectivityManager.EXTRA_NO_CONNECTIVITY, false) ? "none" : "connected")
                            .append(isInitialStickyBroadcast() ? "" : " (not sticky)");
                    received.countDown();
                }
            };
            Intent sticky = context.registerReceiver(receiver, new IntentFilter(ConnectivityManager.CONNECTIVITY_ACTION));
            received.await(20, TimeUnit.SECONDS);
            context.unregisterReceiver(receiver);
            out.append(" broadcast=").append(sticky != null).append(',').append(heard);

            if (active != null) {
                try (Socket socket = active.getSocketFactory().createSocket()) {
                    socket.connect(new InetSocketAddress(active.getByName(host), 80), 20000);
                    out.append(" bound=").append(socket.isConnected());
                }
            }
        } catch (Throwable t) {
            out.append(" error=").append(t);
        }
        return out.toString();
    }
}
