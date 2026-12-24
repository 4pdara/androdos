// SPDX-License-Identifier: Apache-2.0
package com.androdos.webview;

import android.content.Context;
import android.content.res.Configuration;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.util.SparseArray;

import java.io.File;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicLong;

/**
 * Process-wide state of the provider: which WebView2 runtime the engine
 * admitted (ANDRODOS_WEBVIEW_RUNTIME, set by the engine outside the
 * AppContainer after it checked the runtime's version and signature), the one
 * WebView2 environment of the app (its user data folder under the app's data
 * directory), the views by id, and the provider's threads: "JavaBridge" for
 * addJavascriptInterface calls and "WebViewIO" for shouldInterceptRequest,
 * as Android's WebView runs them off the UI thread.
 */
final class Engine {
    static final String ORIGIN = "https://appassets.androdos.test/";
    static final String INSTALL = "https://go.microsoft.com/fwlink/p/?LinkId=2124703";

    private static final Object LOCK = new Object();
    private static Context app;
    private static String status;          // "available" or "unavailable reason=..."
    private static String reason;          // no-runtime, runtime-too-old, ...
    private static String runtimeVersion;  // as the engine read it
    private static String runtimeFolder;
    private static String browserVersion;
    private static boolean started, announced;
    private static int nextView = 1;
    private static final SparseArray<View2> VIEWS = new SparseArray<>();
    private static Handler bridgeThread, ioThread, main;
    private static final AtomicLong NEXT_ID = new AtomicLong(1);
    private static final Map<Long, Object[]> COOKIES = new HashMap<>();

    private Engine() {}

    static void init(Context application) {
        synchronized (LOCK) {
            if (app == null) {
                app = application;
                main = new Handler(Looper.getMainLooper());
            }
        }
    }

    static Context app() {
        synchronized (LOCK) {
            return app;
        }
    }

    /**
     * What the engine decided at launch, from the host services
     * (com.androdos.host.HostWebViewRuntime): "ok|<version>|" or
     * "unavailable|<reason>|<version>"; null for a process the engine did not
     * prepare. It is not in the app's environment, and the runtime's folder
     * (a host path) stays with the engine.
     */
    private static String admitted() {
        try {
            return (String) Class.forName("com.androdos.host.HostWebViewRuntime").getMethod("admitted").invoke(null);
        } catch (ReflectiveOperationException | LinkageError e) {
            return null;
        }
    }

    /** What the engine decided at launch: "ok|<version>|" or "unavailable|<reason>|<version>". */
    private static void readRuntime() {
        if (status != null) {
            return;
        }
        String value = admitted();
        String[] parts = value == null ? new String[0] : value.split("\\|", -1);
        if (parts.length >= 3 && "ok".equals(parts[0])) {
            status = "available";
            runtimeVersion = parts[1];
            runtimeFolder = parts[2];
        } else if (parts.length >= 2 && "unavailable".equals(parts[0])) {
            status = "unavailable";
            reason = parts[1];
            runtimeVersion = parts.length > 2 && !parts[2].isEmpty() ? parts[2] : null;
        } else {
            // A process the engine did not prepare for WebView (no job request channel).
            status = "unavailable";
            reason = "not-admitted";
        }
    }

    /** True when WebView2 can be used in this process; prints the user-facing line once. */
    static boolean available() {
        synchronized (LOCK) {
            readRuntime();
            if (!announced) {
                announced = true;
                if ("available".equals(status)) {
                    System.err.println("ANDRODOS_WEBVIEW=available version=" + runtimeVersion);
                } else {
                    announce();
                }
            }
            return "available".equals(status);
        }
    }

    private static void announce() {
        // One line for the user (and the manager): what is missing and where
        // Microsoft's Evergreen WebView2 runtime comes from. AndroDos never ships it.
        System.err.println("ANDRODOS_WEBVIEW=unavailable reason=" + reason
                + (runtimeVersion != null ? " version=" + runtimeVersion : "")
                + (("no-runtime".equals(reason) || "runtime-too-old".equals(reason)) ? " install=" + INSTALL : ""));
    }

    static void unavailable(String why, String version) {
        synchronized (LOCK) {
            readRuntime();
            if (!"available".equals(status) && reason != null) {
                return;
            }
            status = "unavailable";
            reason = why;
            if (version != null) {
                runtimeVersion = version;
            }
            announced = true;
            announce();
        }
        for (View2 view : views()) {
            view.becameUnavailable();
        }
    }

    static String reason() {
        synchronized (LOCK) {
            readRuntime();
            return reason;
        }
    }

    static String runtimeVersion() {
        synchronized (LOCK) {
            readRuntime();
            return browserVersion != null ? browserVersion : runtimeVersion;
        }
    }

    /** Starts the app's WebView2 environment once (the engine first admits WebView2 processes to the job). */
    static boolean start(Context context) {
        if (!available()) {
            return false;
        }
        synchronized (LOCK) {
            if (started) {
                return true;
            }
            Context base = context != null ? context : app;
            String suffix = Provider.dataDirectorySuffix();
            File data = new File(base.getDataDir(), "app_webview" + (suffix != null ? "_" + suffix : ""));
            Configuration config = base.getResources().getConfiguration();
            Locale locale = config.getLocales().isEmpty() ? Locale.getDefault() : config.getLocales().get(0);
            int result;
            try {
                result = WebView2Native.nativeStart(runtimeFolder, data.getPath(),
                        base.getPackageName() + "\n" + locale.toLanguageTag() + "\n" + proxy());
            } catch (UnsatisfiedLinkError e) {
                result = -1;
            }
            if (result != 0) {
                String why = result == -1 ? "library-not-loaded" : result == -2 ? "job-refused" : "no-window-thread";
                status = "unavailable";
                reason = why;
                announce();
                return false;
            }
            started = true;
            HandlerThread bridge = new HandlerThread("JavaBridge");
            bridge.setDaemon(true);
            bridge.start();
            bridgeThread = new Handler(bridge.getLooper());
            HandlerThread io = new HandlerThread("WebViewIO");
            io.setDaemon(true);
            io.start();
            ioThread = new Handler(io.getLooper());
            return true;
        }
    }

    /** The app's proxy as "host:port" (Android's WebView reads it here too), or "". It is WebView2's from its start on. */
    private static String proxy() {
        String host = System.getProperty("http.proxyHost"), port = System.getProperty("http.proxyPort");
        return host != null && host.matches("[A-Za-z0-9.-]{1,255}") && port != null && port.matches("[0-9]{1,5}") ? host + ":" + port : "";
    }

    static boolean started() {
        synchronized (LOCK) {
            return started;
        }
    }

    static int register(View2 view) {
        synchronized (LOCK) {
            int id = nextView++;
            VIEWS.put(id, view);
            return id;
        }
    }

    static void unregister(int id) {
        synchronized (LOCK) {
            VIEWS.remove(id);
        }
    }

    private static View2[] views() {
        synchronized (LOCK) {
            View2[] all = new View2[VIEWS.size()];
            for (int i = 0; i < all.length; i++) {
                all[i] = VIEWS.valueAt(i);
            }
            return all;
        }
    }

    static Handler bridgeThread() {
        synchronized (LOCK) {
            return bridgeThread;
        }
    }

    static Handler ioThread() {
        synchronized (LOCK) {
            return ioThread;
        }
    }

    static Handler main() {
        synchronized (LOCK) {
            return main;
        }
    }

    static long nextId() {
        return NEXT_ID.getAndIncrement();
    }

    /** The Chrome major version of the runtime, for Android's user agent form. */
    static String chromeMajor() {
        String version = runtimeVersion();
        if (version == null || version.isEmpty()) {
            return "0";
        }
        int dot = version.indexOf('.');
        return dot > 0 ? version.substring(0, dot) : version;
    }

    /** Android WebView's default user agent ("; wv"), with the runtime's Chromium major version. */
    static String defaultUserAgent(Context context) {
        Context c = context != null ? context : app();
        boolean phone = c == null || c.getResources().getConfiguration().smallestScreenWidthDp < 600;
        return "Mozilla/5.0 (Linux; Android " + Build.VERSION.RELEASE + "; " + Build.MODEL + " Build/" + Build.ID
                + "; wv) AppleWebKit/537.36 (KHTML, like Gecko) Version/4.0 Chrome/" + chromeMajor() + ".0.0.0"
                + (phone ? " Mobile" : "") + " Safari/537.36";
    }

    // ------------------------------------------------------------ cookies
    /** Runs a cookie operation; {@code wait} blocks the caller up to 10 s for the result. */
    static String cookie(int op, String url, String value, boolean wait, final android.webkit.ValueCallback<?> callback,
            final boolean booleanResult) {
        if (!start(null)) {
            if (callback != null) {
                deliver(callback, booleanResult ? (Object) Boolean.FALSE : null);
            }
            return null;
        }
        long id = nextId();
        CountDownLatch done = new CountDownLatch(1);
        Object[] slot = new Object[] {done, null, callback, booleanResult};
        synchronized (COOKIES) {
            COOKIES.put(id, slot);
        }
        WebView2Native.command(0, WebView2Native.OP_COOKIE, id, url, value, null, new int[] {op}, null, 0);
        if (!wait) {
            return null;
        }
        try {
            if (!done.await(20, TimeUnit.SECONDS)) {
                return null;
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return null;
        }
        return (String) slot[1];
    }

    @SuppressWarnings({"unchecked", "rawtypes"})
    private static void deliver(final android.webkit.ValueCallback callback, final Object value) {
        Handler handler = main();
        if (handler == null) {
            callback.onReceiveValue(value);
            return;
        }
        handler.post(new Runnable() {
            @Override public void run() {
                callback.onReceiveValue(value);
            }
        });
    }

    // ------------------------------------------------------------- events
    static void event(int view, int kind, long id, String s1, String s2, String s3, int[] ints, byte[] bytes) {
        if (kind == WebView2Native.EVENT_READY) {
            int hr = ints != null && ints.length > 0 ? ints[0] : -1;
            synchronized (LOCK) {
                if (s1 != null && !s1.isEmpty()) {
                    browserVersion = s1;
                }
            }
            System.err.println("ANDRODOS_WEBVIEW_ENVIRONMENT hr=0x" + Integer.toHexString(hr) + " browser=" + s1);
            if (hr != 0) {
                unavailable("environment-failed", null);
            }
            return;
        }
        if (kind == WebView2Native.EVENT_COOKIE) {
            Object[] slot;
            synchronized (COOKIES) {
                slot = COOKIES.remove(id);
            }
            if (slot == null) {
                return;
            }
            boolean ok = ints != null && ints.length > 0 && ints[0] != 0;
            slot[1] = s1;
            ((CountDownLatch) slot[0]).countDown();
            if (slot[2] != null) {
                deliver((android.webkit.ValueCallback<?>) slot[2], (Boolean) slot[3] ? (Object) Boolean.valueOf(ok) : s1);
            }
            return;
        }
        if (kind == WebView2Native.EVENT_TEST) {
            return;  // printed by the engine
        }
        View2 target;
        synchronized (LOCK) {
            target = VIEWS.get(view);
        }
        if (target != null) {
            target.event(kind, id, s1, s2, s3, ints, bytes);
        } else if (kind == WebView2Native.EVENT_REQUEST) {
            // A request of a view that is gone: let it continue.
            WebView2Native.command(view, WebView2Native.OP_RESPOND, id, null, null, null, new int[] {0}, null, 0);
        } else if (kind == WebView2Native.EVENT_DIALOG) {
            WebView2Native.command(view, WebView2Native.OP_DIALOG, id, null, null, null, new int[] {0}, null, 0);
        } else if (kind == WebView2Native.EVENT_CERTIFICATE) {
            WebView2Native.command(view, WebView2Native.OP_CERTIFICATE, id, null, null, null, new int[] {0}, null, 0);
        }
    }
}
