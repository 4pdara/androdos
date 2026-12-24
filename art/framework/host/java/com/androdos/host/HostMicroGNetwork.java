// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import java.io.IOException;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLConnection;
import java.net.URLStreamHandler;
import java.net.URLStreamHandlerFactory;

/**
 * Time limits for microG's own requests to Google ({@link HttpURLConnection}),
 * in microG's process only (art/framework/MICROG-HOST.md "Google account and
 * push"). microG sets none, and Android's default is to wait for ever: its
 * sign-in screen would show "connecting" without an end. A request that is not
 * answered fails here, and microG shows its own message. What microG sends is
 * not changed.
 */
final class HostMicroGNetwork {
    private static final int CONNECT_MILLIS = 20000, READ_MILLIS = 45000;

    private HostMicroGNetwork() {}

    /** Before any of microG's code runs. */
    static void start() {
        URL.setURLStreamHandlerFactory(new URLStreamHandlerFactory() {
            @Override public URLStreamHandler createURLStreamHandler(String protocol) {
                return "https".equals(protocol) ? new Handler(443, "com.android.okhttp.HttpsHandler")
                        : "http".equals(protocol) ? new Handler(80, "com.android.okhttp.HttpHandler") : null;
            }
        });
    }

    private static final class Handler extends URLStreamHandler {
        private final int port;
        private final String platform;

        Handler(int port, String platform) {
            this.port = port;
            this.platform = platform;
        }

        @Override
        protected int getDefaultPort() {
            return port;
        }

        @Override
        protected URLConnection openConnection(URL url) throws IOException {
            return open(url, null);
        }

        @Override
        protected URLConnection openConnection(URL url, java.net.Proxy proxy) throws IOException {
            return open(url, proxy);
        }

        private URLConnection open(URL url, java.net.Proxy proxy) throws IOException {
            URL own;
            try {
                own = new URL(null, url.toExternalForm(), (URLStreamHandler) Class.forName(platform).getConstructor().newInstance());
            } catch (ReflectiveOperationException e) {
                throw new IOException("No handler for " + url.getProtocol(), e);
            }
            URLConnection connection = proxy == null ? own.openConnection() : own.openConnection(proxy);
            connection.setConnectTimeout(CONNECT_MILLIS);
            connection.setReadTimeout(READ_MILLIS);
            return connection;
        }
    }
}
