// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.Proxy;
import android.net.ProxyInfo;
import android.net.http.SslError;
import android.webkit.SslErrorHandler;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.security.cert.X509Certificate;
import java.util.Arrays;
import java.util.Collections;
import java.util.Random;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

import javax.net.ssl.SSLHandshakeException;

/**
 * The internet behind a filter (art/framework/FILTERED-NETWORK.md): its proxy and its certificate are Windows', the names under
 * androdos.test exist only behind that proxy. scripts/filtered-windows-tests.py is the filter.
 */
final class Filtered {
    private static final String FILTERED = "https://filtered.androdos.test/";
    private static final CountDownLatch told = new CountDownLatch(1);

    private Filtered() {}

    static void start(final Activity activity, final boolean later) {
        activity.setContentView(new android.widget.TextView(activity));
        activity.registerReceiver(new BroadcastReceiver() {
            @Override
            public void onReceive(Context context, Intent intent) {
                ProxyInfo proxy = intent.getParcelableExtra("android.intent.extra.PROXY_INFO");
                if (proxy != null && proxy.getPort() > 0) {
                    told.countDown();
                }
            }
        }, new IntentFilter(Proxy.PROXY_CHANGE_ACTION));
        new Thread("filtered") {
            @Override
            public void run() {
                record(activity, "roots", new Check() {
                    @Override
                    public String run() throws Exception {
                        return roots();
                    }
                });
                if (later) {
                    record(activity, "no_proxy", new Check() {
                        @Override
                        public String run() {
                            return System.getProperty("http.proxyHost") == null && manager(activity).getDefaultProxy() == null ? "ok" : "a proxy";
                        }
                    });
                    // The script turns Windows' proxy on now.
                    record(activity, "proxy_change", new Check() {
                        @Override
                        public String run() throws Exception {
                            return told.await(60, TimeUnit.SECONDS) ? "ok" : "not told";
                        }
                    });
                }
                requests(activity);
                page(activity, "page", FILTERED + "page");
                page(activity, "page_untrusted", "https://untrusted.androdos.test/page");
                AppsActivity.record(activity, "filtered_end", "1");
            }
        }.start();
    }

    private interface Check {
        String run() throws Exception;
    }

    private static void record(Activity activity, String name, Check check) {
        String result;
        try {
            result = check.run();
        } catch (Throwable e) {
            result = String.valueOf(e);
        }
        AppsActivity.record(activity, name, result);
    }

    private static ConnectivityManager manager(Context context) {
        return (ConnectivityManager) context.getSystemService(Context.CONNECTIVITY_SERVICE);
    }

    /** The certificates' files, and those of the filter that apps trust. */
    private static String roots() throws Exception {
        String[] files = new File("/system/etc/security/cacerts").list();
        KeyStore store = KeyStore.getInstance("AndroidCAStore");
        store.load(null, null);
        String[] own = new String[0];
        for (String alias : Collections.list(store.aliases())) {
            X509Certificate one = (X509Certificate) store.getCertificate(alias);
            String name = one == null ? "" : one.getSubjectX500Principal().getName();
            if (name.contains("AndroDos test")) {
                own = Arrays.copyOf(own, own.length + 1);
                own[own.length - 1] = name.replaceAll(".*CN=AndroDos test ([a-z]+).*", "$1");
            }
        }
        Arrays.sort(own);
        return (files == null ? 0 : files.length) + " " + String.join(",", own);
    }

    private static byte[] read(InputStream in) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] part = new byte[8192];
        for (int n; (n = in.read(part)) > 0; ) {
            out.write(part, 0, n);
        }
        return out.toByteArray();
    }

    private static byte[] get(String url, byte[] body) throws Exception {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setConnectTimeout(30000);
        c.setReadTimeout(30000);
        try {
            if (body != null) {
                c.setDoOutput(true);
                c.setFixedLengthStreamingMode(body.length);
                try (OutputStream out = c.getOutputStream()) {
                    out.write(body);
                }
            }
            return c.getResponseCode() == 200 ? read(c.getInputStream()) : ("status " + c.getResponseCode()).getBytes(StandardCharsets.UTF_8);
        } finally {
            c.disconnect();
        }
    }

    private static String text(String url) throws Exception {
        return new String(get(url, null), StandardCharsets.UTF_8);
    }

    private static void requests(final Activity activity) {
        record(activity, "proxy", new Check() {
            @Override
            public String run() {
                ConnectivityManager manager = manager(activity);
                ProxyInfo proxy = manager.getDefaultProxy();
                Network network = manager.getActiveNetwork();
                LinkProperties link = network == null ? null : manager.getLinkProperties(network);
                if (proxy == null || link == null || !proxy.equals(link.getHttpProxy())) {
                    return "proxy " + proxy + ", link " + (link == null ? null : link.getHttpProxy());
                }
                return proxy.getHost().equals(System.getProperty("https.proxyHost")) && String.valueOf(proxy.getPort()).equals(System.getProperty("https.proxyPort"))
                        ? "ok" : "the properties";
            }
        });
        record(activity, "https", new Check() {
            @Override
            public String run() throws Exception {
                String got = text(FILTERED + "hello");
                return got.equals("filtered /hello") ? "ok" : got;
            }
        });
        record(activity, "http", new Check() {
            @Override
            public String run() throws Exception {
                String got = text("http://plain.androdos.test/hello?a=b");
                return got.equals("plain /hello?a=b") ? "ok" : got;
            }
        });
        record(activity, "untrusted", new Check() {
            @Override
            public String run() throws Exception {
                try {
                    return text("https://untrusted.androdos.test/");
                } catch (SSLHandshakeException e) {
                    return "ok";
                }
            }
        });
        record(activity, "large", new Check() {
            @Override
            public String run() throws Exception {
                byte[] sent = new byte[3 << 20];
                new Random(1).nextBytes(sent);
                return Arrays.equals(sent, get(FILTERED + "echo", sent)) && Arrays.equals(sent, get("http://plain.androdos.test/echo", sent)) ? "ok" : "other bytes";
            }
        });
        record(activity, "many", new Check() {
            @Override
            public String run() throws Exception {
                final AtomicInteger good = new AtomicInteger();
                Thread[] all = new Thread[24];
                for (int i = 0; i < all.length; i++) {
                    final int number = i;
                    all[i] = new Thread() {
                        @Override
                        public void run() {
                            try {
                                if (text((number % 2 == 0 ? FILTERED : "http://plain.androdos.test/") + number).endsWith("/" + number)) {
                                    good.incrementAndGet();
                                }
                            } catch (Exception e) {
                                // counted as missing
                            }
                        }
                    };
                    all[i].start();
                }
                for (Thread one : all) {
                    one.join();
                }
                return good.get() == all.length ? "ok" : "only " + good.get();
            }
        });
        // An exception of Windows' setting: not through the proxy, which the script sees.
        record(activity, "direct", new Check() {
            @Override
            public String run() throws Exception {
                return text("http://example.com/").contains("Example Domain") && text("https://example.com/").contains("Example Domain") ? "ok" : "another page";
            }
        });
    }

    /** A page in a WebView: its title, or why there is none. */
    private static void page(final Activity activity, final String name, final String url) {
        final CountDownLatch done = new CountDownLatch(1);
        final String[] result = new String[1];
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                WebView view = new WebView(activity);  // now, and not before: the proxy is a WebView's from its start on
                activity.setContentView(view);
                view.setWebViewClient(new WebViewClient() {
                    @Override
                    public void onPageFinished(WebView view, String finished) {
                        if (result[0] == null) {
                            result[0] = "title " + view.getTitle();
                        }
                        done.countDown();
                    }

                    @Override
                    public void onReceivedSslError(WebView view, SslErrorHandler handler, SslError error) {
                        result[0] = "certificate";
                        handler.cancel();
                        done.countDown();
                    }

                    @Override
                    public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
                        if (request.isForMainFrame() && result[0] == null) {
                            result[0] = "error " + error.getErrorCode();
                        }
                    }
                });
                view.loadUrl(url);
            }
        });
        record(activity, name, new Check() {
            @Override
            public String run() throws Exception {
                return done.await(60, TimeUnit.SECONDS) ? result[0] : "no answer";
            }
        });
    }
}
