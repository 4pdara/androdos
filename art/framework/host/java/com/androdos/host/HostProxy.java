// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.Intent;
import android.net.Proxy;
import android.net.ProxyInfo;

import java.util.Arrays;

/**
 * The proxy Windows is set to use, for the app (art/framework/FILTERED-NETWORK.md).
 * As a device does for a proxy script, the app gets a small proxy of its own
 * process (art/windows/java/framework_proxy.cpp) that asks Windows about every
 * address: exceptions, scripts and a proxy on this PC itself work for every app
 * the same way. While Windows uses none, neither does the app.
 */
final class HostProxy {
    private static HostChannel channel;
    private static boolean opened;
    private static ProxyInfo own;

    private HostProxy() {}

    /** The app's proxy now; null for none. */
    static synchronized ProxyInfo now() {
        if (!opened) {
            opened = true;
            channel = HostChannel.open("proxy open");
            if (channel != null) {
                start(channel.requestPipe(), channel.answerPipe());
            }
        }
        if (channel == null || !on()) {
            return null;
        }
        if (own == null) {
            int port = listen();
            if (port == 0) {
                HostLog.record("proxy failed");
                return null;
            }
            own = ProxyInfo.buildDirectProxy("127.0.0.1", port, Arrays.asList("localhost", "127.0.0.1"));
            HostLog.record("proxy on");
        }
        return own;
    }

    /** What ConnectivityService and ActivityThread.updateHttpProxy do when a network's proxy changed. */
    static void changed(ProxyInfo before, ProxyInfo now) {
        if (before == null ? now == null : before.equals(now)) {
            return;
        }
        HostLog.record(now == null ? "proxy off" : "proxy in use");
        Proxy.setHttpProxyConfiguration(now);
        HostBroadcasts.sticky(new Intent(Proxy.PROXY_CHANGE_ACTION).putExtra(Proxy.EXTRA_PROXY_INFO,
                now != null ? now : ProxyInfo.buildDirectProxy("", 0)));
    }

    /** The engine's pipes: from here on the native part alone uses them. */
    private static native void start(long requests, long answers);

    /** Whether Windows is set to use a proxy. */
    private static native boolean on();

    /** Begins the app's own proxy; its port, or 0. */
    private static native int listen();
}
