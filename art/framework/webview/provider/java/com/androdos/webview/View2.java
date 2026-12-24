// SPDX-License-Identifier: Apache-2.0
package com.androdos.webview;

import android.app.Activity;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Picture;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.net.http.SslCertificate;
import android.net.http.SslError;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Message;
import android.print.PrintDocumentAdapter;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.util.Base64;
import android.util.Log;
import android.view.DragEvent;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceControl;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.view.ViewRootImpl;
import android.view.ViewTreeObserver;
import android.view.WindowManager;
import android.view.WindowManagerGlobal;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeProvider;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.webkit.ConsoleMessage;
import android.webkit.DownloadListener;
import android.webkit.JavascriptInterface;
import android.webkit.JsDialogHelper;
import android.webkit.JsPromptResult;
import android.webkit.JsResult;
import android.webkit.SslErrorHandler;
import android.webkit.ValueCallback;
import android.webkit.WebBackForwardList;
import android.webkit.WebChromeClient;
import android.webkit.WebHistoryItem;
import android.webkit.WebMessage;
import android.webkit.WebMessagePort;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.webkit.WebViewProvider;
import android.webkit.WebViewRenderProcess;
import android.webkit.WebViewRenderProcessClient;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedWriter;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.Executor;

/**
 * One {@code android.webkit.WebView}'s provider: a Microsoft Edge WebView2
 * windowed controller, a child of the activity's Win32 window at the view's
 * position and size, clipped to its visible part, following layout, scroll,
 * visibility and resizes (art/framework/WEBVIEW-HOST.md, milestone 2).
 *
 * <p>Threads, as Android's WebView: API calls and WebViewClient/WebChromeClient
 * callbacks on the WebView's thread; addJavascriptInterface methods on the
 * "JavaBridge" thread, the page waiting synchronously for their result;
 * shouldInterceptRequest on "WebViewIO".
 *
 * <p>Files of the app (file:///android_asset, file:///android_res, file://)
 * are served under {@link Engine#ORIGIN} (WebView2 has no file:// hook); the
 * app always sees the Android URL. content:// is a custom scheme of the
 * environment. Every such request, and every request when the app's client
 * overrides shouldInterceptRequest, asks the app first.
 */
final class View2 implements WebViewProvider, WebViewProvider.ViewDelegate, WebViewProvider.ScrollDelegate {
    private static final String TAG = "AndroDosWebView";
    private static final String ASSETS = Engine.ORIGIN + "android_asset/";
    private static final String RESOURCES = Engine.ORIGIN + "android_res/";
    private static final String FILES = Engine.ORIGIN + "file/";
    private static final String BRIDGE_PATH = "__androdos_bridge__/";
    private static final String BRIDGE = Engine.ORIGIN + BRIDGE_PATH;
    private static final long DOM_STORAGE_SCRIPT = -1;
    /** Without DOM storage, Android's window.localStorage and sessionStorage are null. */
    private static final String NO_DOM_STORAGE = "(function(){try{Object.defineProperty(window,'localStorage',{value:null,configurable:true});"
            + "Object.defineProperty(window,'sessionStorage',{value:null,configurable:true});}catch(e){}})();";

    private final WebView webView;
    private final WebView.PrivateAccess access;
    private final Context context;
    private final Handler handler;
    private final int id;
    private final Settings settings;
    private volatile WebViewClient client = new WebViewClient();
    private volatile WebChromeClient chrome;
    private volatile DownloadListener download;
    private WebViewRenderProcessClient renderClient;
    private final Map<String, Object> interfaces = new HashMap<>();
    private final Map<String, Long> interfaceScripts = new HashMap<>();
    private final Map<Long, ValueCallback<String>> scripts = new HashMap<>();
    private final Map<String, Object[]> documents = new HashMap<>();
    private final List<Object[]> queued = new ArrayList<>();
    private boolean created, destroyed, domScriptAdded, observing;
    private volatile boolean unavailable;
    private boolean interceptAll, askNavigation;
    private int[] geometry;
    private float scale = 1f;
    private String url, originalUrl, title;
    private int progress, contentHeight;
    private boolean canBack, canForward, paused;
    private String composing;

    private final ViewTreeObserver.OnPreDrawListener preDraw = new ViewTreeObserver.OnPreDrawListener() {
        @Override public boolean onPreDraw() {
            updateBounds();
            return true;
        }
    };
    private final ViewTreeObserver.OnScrollChangedListener scrolled = new ViewTreeObserver.OnScrollChangedListener() {
        @Override public void onScrollChanged() {
            updateBounds();
        }
    };
    private final ViewTreeObserver.OnGlobalLayoutListener laidOut = new ViewTreeObserver.OnGlobalLayoutListener() {
        @Override public void onGlobalLayout() {
            updateBounds();
        }
    };

    View2(WebView webView, WebView.PrivateAccess access) {
        this.webView = webView;
        this.access = access;
        this.context = webView.getContext();
        Looper looper = Looper.myLooper();
        this.handler = new Handler(looper != null ? looper : Looper.getMainLooper());
        this.id = Engine.register(this);
        this.settings = new Settings(this, context);
        this.overlays = new Overlays(webView, handler, new Runnable() {
            @Override public void run() {
                updateBounds();
            }
        });
    }

    /** How long a page waits for its view to get a place in a window before it loads without one. */
    private static final long DETACHED_MS = 500;
    private boolean detachedDue;

    /**
     * A WebView the app loads without putting it on screen (it only runs a
     * page's script, as a decoder) works on Android; here its controller gets
     * a hidden window of its own, moved to the activity's when the view is
     * attached after all.
     */
    private final Runnable detachedStart = new Runnable() {
        @Override public void run() {
            updateBounds();  // on screen by now
            if (created || destroyed || unavailable) {
                return;
            }
            if (!Engine.start(context)) {
                becameUnavailable();
                String failing = url;
                if (failing != null) {
                    failLoad(failing);
                }
                return;
            }
            create(0, new int[9]);
        }
    };

    // ----------------------------------------------------------- commands
    private void send(int kind, long requestId, String s1, String s2, String s3, int[] ints, byte[] bytes) {
        synchronized (this) {
            if (destroyed || unavailable) {
                return;
            }
            if (!created) {
                queued.add(new Object[] {kind, requestId, s1, s2, s3, ints, bytes});
                if ((kind == WebView2Native.OP_NAVIGATE || kind == WebView2Native.OP_SCRIPT) && !detachedDue) {
                    detachedDue = true;
                    handler.postDelayed(detachedStart, DETACHED_MS);
                }
                return;
            }
        }
        WebView2Native.command(id, kind, requestId, s1, s2, s3, ints, bytes, 0);
    }

    private void input(String method, JSONObject parameters) {
        send(WebView2Native.OP_INPUT, 0, method, parameters.toString(), null, null, null);
    }

    void settingsChanged() {
        boolean zoom = settings.supportZoom() && settings.getBuiltInZoomControls();
        send(WebView2Native.OP_SETTINGS, 0, settings.effectiveUserAgent(), null, null,
                new int[] {settings.javaScript() ? 1 : 0, 1, zoom ? 1 : 0}, null);
        boolean storage = settings.domStorage();
        synchronized (this) {
            // Before the controller exists only the state at creation counts
            // (updateBounds): an add and its removal both queued would race
            // the first navigation, which could keep the script.
            if (!created || storage == !domScriptAdded) {
                return;
            }
            domScriptAdded = !storage;
        }
        send(WebView2Native.OP_DOCUMENT_SCRIPT, DOM_STORAGE_SCRIPT, storage ? null : NO_DOM_STORAGE, null, null, null, null);
    }

    private void clientChanged() {
        WebViewClient c = client;
        boolean intercept = overrides(c, "shouldInterceptRequest", WebView.class, WebResourceRequest.class)
                || overrides(c, "shouldInterceptRequest", WebView.class, String.class);
        boolean ask = overrides(c, "shouldOverrideUrlLoading", WebView.class, WebResourceRequest.class)
                || overrides(c, "shouldOverrideUrlLoading", WebView.class, String.class);
        int forced;
        synchronized (this) {
            interceptAll = intercept;
            askNavigation = ask;
            forced = foreignDocuments();
        }
        send(WebView2Native.OP_CLIENT, 0, null, null, null, new int[] {intercept || forced > 0 ? 1 : 0, ask ? 1 : 0}, null);
    }

    /** How many documents wait at addresses that are not this provider's own (call with the lock held). */
    private int foreignDocuments() {
        int count = 0;
        for (String at : documents.keySet()) {
            if (!at.startsWith(Engine.ORIGIN) && !at.startsWith("content:")) {
                count++;
            }
        }
        return count;
    }

    /**
     * An address as the browser writes it in its requests: "https://127.0.0.1" is asked for as
     * "https://127.0.0.1/" (AntennaPod's notes), scheme and host in small letters, no fragment,
     * and spaces and other letters than ASCII escaped.
     */
    static String canonical(String web) {
        int fragment = web.indexOf('#');
        String text = fragment < 0 ? web : web.substring(0, fragment);
        int host = text.indexOf("://");
        if (host > 0) {
            int end = host + 3;
            while (end < text.length() && "/?".indexOf(text.charAt(end)) < 0) {
                end++;
            }
            String rest = text.substring(end);
            text = text.substring(0, end).toLowerCase(java.util.Locale.ROOT) + (rest.startsWith("/") ? "" : "/") + rest;
        }
        StringBuilder out = new StringBuilder();
        for (byte b : text.getBytes(StandardCharsets.UTF_8)) {
            int c = b & 0xff;
            if (c > 0x20 && c < 0x7f && c != '"' && c != '<' && c != '>') {
                out.append((char) c);
            } else {
                out.append('%').append(Character.toUpperCase(Character.forDigit(c >> 4, 16)))
                        .append(Character.toUpperCase(Character.forDigit(c & 15, 16)));
            }
        }
        return out.toString();
    }

    private static boolean overrides(Object object, String name, Class<?>... parameters) {
        if (object == null) {
            return false;
        }
        try {
            return object.getClass().getMethod(name, parameters).getDeclaringClass() != WebViewClient.class;
        } catch (NoSuchMethodException e) {
            return false;
        }
    }

    // ------------------------------------------------------- the provider
    @Override
    public void init(Map<String, Object> javaScriptInterfaces, boolean privateBrowsing) {
        // As Chromium's WebView: the view takes focus (also in touch mode, for
        // the input method) and draws (its placeholder when unavailable).
        webView.setFocusable(true);
        webView.setFocusableInTouchMode(true);
        webView.setWillNotDraw(false);
        // WebView2 itself starts when a view first has a place in a window (or
        // CookieManager is used): an app that only constructs a WebView (Markor
        // does, in Application.onCreate) never loads WebView2 into its process
        // and keeps its one-process job.
        if (!Engine.available()) {
            becameUnavailable();
        }
        if (javaScriptInterfaces != null) {
            for (Map.Entry<String, Object> e : javaScriptInterfaces.entrySet()) {
                addJavascriptInterface(e.getValue(), e.getKey());
            }
        }
        clientChanged();
        settingsChanged();
    }

    void becameUnavailable() {
        unavailable = true;
        webView.postInvalidate();
    }

    /** The view's place in its activity's Win32 window; the controller is created the first time it is known. */
    void updateBounds() {
        if (destroyed || unavailable) {
            return;
        }
        ViewRootImpl root = webView.getViewRootImpl();
        SurfaceControl layer = root != null ? root.getSurfaceControl() : null;
        if (layer == null || !layer.isValid()) {
            return;
        }
        long[] window;
        try {
            window = WebView2Native.nativeWindow(layer);
        } catch (UnsatisfiedLinkError e) {
            Engine.unavailable("library-not-loaded", null);
            return;
        }
        if (window == null || window[0] == 0) {
            return;
        }
        if (!created && !Engine.start(context)) {
            becameUnavailable();
            return;
        }
        int[] location = new int[2];
        webView.getLocationInWindow(location);
        Rect visible = new Rect();
        boolean any = webView.getGlobalVisibleRect(visible);
        boolean shown = any && webView.isShown() && webView.getWindowVisibility() == View.VISIBLE
                && webView.getWidth() > 0 && webView.getHeight() > 0;
        int ox = (int) window[1], oy = (int) window[2];
        int[] g = {location[0] + ox, location[1] + oy, webView.getWidth(), webView.getHeight(),
            visible.left + ox, visible.top + oy, visible.right + ox, visible.bottom + oy, shown ? 1 : 0};
        windowsOver = false;
        if (shown) {
            g = withCover(g, window[0]);
        }
        covered = windowsOver;
        if (!create(window[0], g)) {
            synchronized (this) {
                if (!Arrays.equals(g, geometry) || place != window[0]) {
                    geometry = g;
                    place = window[0];
                    WebView2Native.command(id, WebView2Native.OP_BOUNDS, 0, null, null, null, g, null, window[0]);
                }
            }
        }
        if (shown) {
            updateBackground();
        }
    }

    /** Whether a window of the app is over the page (the UI thread's). */
    private boolean covered, windowsOver;
    private int coverChecks;
    private final Overlays overlays;

    /**
     * Nothing of this view changes when a dialog or a popup opens over it, but
     * its window loses the focus once the other has drawn, and gets it back.
     */
    private final Runnable coverCheck = new Runnable() {
        @Override public void run() {
            covered = false;
            updateBounds();
            if (covered || --coverChecks > 0) {
                handler.postDelayed(this, 100);
            }
        }
    };

    /** {@code g} with the app's windows shown over the page in the same activity's window (ADW_OP_BOUNDS). */
    private int[] withCover(int[] g, long window) {
        Rect page = new Rect(g[4], g[5], g[6], g[7]);
        View own = webView.getRootView();
        List<Integer> found = new ArrayList<>();
        // The views of its own window that Android draws after this one.
        int[] inWindow = new int[2];
        webView.getLocationInWindow(inWindow);
        int ownX = g[0] - inWindow[0], ownY = g[1] - inWindow[1];
        for (Rect hole : overlays.over(new Rect(g[4] - ownX, g[5] - ownY, g[6] - ownX, g[7] - ownY))) {
            Collections.addAll(found, hole.left + ownX, hole.top + ownY, hole.right + ownX, hole.bottom + ownY);
        }
        boolean above = false, modal = false;
        for (View other : WindowManagerGlobal.getInstance().getWindowViews()) {  // in the order they were added
            if (other == own) {
                above = true;
                continue;
            }
            ViewRootImpl root = above && other.isShown() ? other.getViewRootImpl() : null;
            SurfaceControl layer = root != null ? root.getSurfaceControl() : null;
            long[] place = layer != null && layer.isValid() ? WebView2Native.nativeWindow(layer) : null;
            if (place == null || place[0] != window || found.size() >= 800) {  // a command takes 1024 numbers
                continue;
            }
            int x = (int) place[1], y = (int) place[2];
            if (Rect.intersects(page, new Rect(x, y, x + other.getWidth(), y + other.getHeight()))) {
                Collections.addAll(found, x, y, x + other.getWidth(), y + other.getHeight());
                windowsOver = true;
                int flags = other.getLayoutParams() instanceof WindowManager.LayoutParams ? ((WindowManager.LayoutParams) other.getLayoutParams()).flags : 0;
                modal |= (flags & (WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL | WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE
                        | WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE)) == 0;
            }
        }
        if (found.isEmpty()) {
            return g;
        }
        int[] all = Arrays.copyOf(g, 10 + found.size());
        all[9] = modal ? 1 : 0;
        for (int i = 0; i < found.size(); i++) {
            all[10 + i] = found.get(i);
        }
        return all;
    }

    /** The view's window (HWND), 0 while it has none. */
    private long place;

    /** Creates the controller, in {@code window} or (0) without a place, and runs what waited for it; false when it exists. */
    private boolean create(long window, int[] g) {
        List<Object[]> flush;
        boolean storage = settings.domStorage();
        synchronized (this) {
            if (created) {
                return false;
            }
            created = true;
            flush = new ArrayList<>(queued);
            queued.clear();
            geometry = g;
            place = window;
            System.err.println("ANDRODOS_WEBVIEW_VIEW id=" + id + " create window=0x" + Long.toHexString(window)
                    + " geometry=" + Arrays.toString(g) + " dom_storage=" + storage);
            WebView2Native.command(id, WebView2Native.OP_CREATE, 0, null, null, null, g, null, window);
            // DOM storage as set when the controller is created, before any queued navigation.
            domScriptAdded = !storage;
            if (!storage) {
                WebView2Native.command(id, WebView2Native.OP_DOCUMENT_SCRIPT, DOM_STORAGE_SCRIPT, NO_DOM_STORAGE, null, null, null, null, 0);
            }
        }
        {
            for (Object[] c : flush) {
                WebView2Native.command(id, (Integer) c[0], (Long) c[1], (String) c[2], (String) c[3], (String) c[4],
                        (int[]) c[5], (byte[]) c[6], 0);
            }
        }
        return true;
    }

    private void hide() {
        synchronized (this) {
            if (!created || geometry == null) {
                return;
            }
            int[] g = geometry.clone();
            g[8] = 0;
            geometry = g;
        }
        WebView2Native.command(id, WebView2Native.OP_BOUNDS, 0, null, null, null, geometry, null, 0);
    }

    // ------------------------------------------------------------ loading
    static String toWeb(String url) {
        if (url == null) {
            return null;
        }
        if (url.startsWith("file:///android_asset/")) {
            return ASSETS + url.substring("file:///android_asset/".length());
        }
        if (url.startsWith("file:///android_res/")) {
            return RESOURCES + url.substring("file:///android_res/".length());
        }
        if (url.startsWith("file:///")) {
            return FILES + url.substring("file:///".length());
        }
        return url;
    }

    static String toAndroid(String web) {
        if (web == null) {
            return null;
        }
        if (web.startsWith(ASSETS)) {
            return "file:///android_asset/" + web.substring(ASSETS.length());
        }
        if (web.startsWith(RESOURCES)) {
            return "file:///android_res/" + web.substring(RESOURCES.length());
        }
        if (web.startsWith(FILES)) {
            return "file:///" + web.substring(FILES.length());
        }
        return web;
    }

    private void failLoad(final String failing) {
        handler.post(new Runnable() {
            @Override public void run() {
                String reason = Engine.reason();
                client.onPageStarted(webView, failing, null);
                client.onReceivedError(webView, new Request(failing, true, false, false, "GET", null),
                        new Error(WebViewClient.ERROR_UNKNOWN, "net::ERR_FAILED (AndroDos WebView unavailable: " + reason + ")"));
                client.onPageFinished(webView, failing);
            }
        });
    }

    @Override
    public void loadUrl(String url, Map<String, String> additionalHttpHeaders) {
        if (url == null) {
            return;
        }
        if (url.startsWith("javascript:")) {
            evaluateJavaScript(url.substring("javascript:".length()), null);
            return;
        }
        this.url = url;
        this.originalUrl = url;
        progress = 0;
        if (unavailable) {
            failLoad(url);
            return;
        }
        StringBuilder headers = new StringBuilder();
        if (additionalHttpHeaders != null) {
            for (Map.Entry<String, String> e : additionalHttpHeaders.entrySet()) {
                headers.append(e.getKey()).append(": ").append(e.getValue()).append("\r\n");
            }
        }
        forget(toWeb(url), false);
        send(WebView2Native.OP_NAVIGATE, 0, toWeb(url), headers.length() > 0 ? headers.toString() : null, "GET", null, null);
    }

    @Override
    public void loadUrl(String url) {
        loadUrl(url, null);
    }

    @Override
    public void postUrl(String url, byte[] postData) {
        this.url = url;
        if (unavailable) {
            failLoad(url);
            return;
        }
        send(WebView2Native.OP_NAVIGATE, 0, toWeb(url), "Content-Type: application/x-www-form-urlencoded\r\n", "POST", null, postData);
    }

    /** Chromium's data: URL form (only what a URL cannot carry is escaped). */
    private static String dataUrl(String data, String mimeType, String encoding) {
        String mime = mimeType == null || mimeType.isEmpty() ? "text/html" : mimeType;
        if ("base64".equalsIgnoreCase(encoding)) {
            return "data:" + mime + ";base64," + data;
        }
        StringBuilder out = new StringBuilder("data:").append(mime).append(',');
        for (byte b : (data == null ? "" : data).getBytes(StandardCharsets.UTF_8)) {
            int c = b & 0xff;
            if (c >= 0x21 && c < 0x7f && c != '%' && c != '#' && c != '?') {
                out.append((char) c);
            } else {
                out.append('%').append(Character.toUpperCase(Character.forDigit(c >> 4, 16)))
                        .append(Character.toUpperCase(Character.forDigit(c & 15, 16)));
            }
        }
        return out.toString();
    }

    @Override
    public void loadData(String data, String mimeType, String encoding) {
        loadUrl(dataUrl(data, mimeType, encoding));
    }

    @Override
    public void loadDataWithBaseURL(String baseUrl, String data, String mimeType, String encoding, String historyUrl) {
        if (baseUrl == null || baseUrl.isEmpty() || baseUrl.startsWith("data:") || "about:blank".equals(baseUrl)) {
            String mime = mimeType == null || mimeType.isEmpty() ? "text/html" : mimeType;
            loadUrl("base64".equalsIgnoreCase(encoding) ? "data:" + mime + ";base64," + data
                    : "data:" + mime + ";charset=utf-8;base64," + Base64.encodeToString(
                            (data == null ? "" : data).getBytes(StandardCharsets.UTF_8), Base64.NO_WRAP));
            return;
        }
        // The document gets the base URL's origin: its request is answered
        // with the data.
        String web = canonical(toWeb(baseUrl));
        byte[] body = "base64".equalsIgnoreCase(encoding) ? Base64.decode(data == null ? "" : data, Base64.DEFAULT)
                : (data == null ? "" : data).getBytes(StandardCharsets.UTF_8);
        String mime = mimeType == null || mimeType.isEmpty() ? "text/html" : mimeType;
        boolean ours = web.startsWith(Engine.ORIGIN) || web.startsWith("content:");
        synchronized (this) {
            documents.put(web, new Object[] {body, mime, "base64".equalsIgnoreCase(encoding) ? null : "utf-8", false});
        }
        if (!ours) {
            clientChanged();
        }
        this.url = baseUrl;
        this.originalUrl = baseUrl;
        if (unavailable) {
            failLoad(baseUrl);
            return;
        }
        send(WebView2Native.OP_NAVIGATE, 0, web, null, "GET", null, null);
    }

    @Override
    public void evaluateJavaScript(String script, ValueCallback<String> resultCallback) {
        long requestId = Engine.nextId();
        if (resultCallback != null) {
            synchronized (scripts) {
                scripts.put(requestId, resultCallback);
            }
        }
        if (unavailable && resultCallback != null) {
            synchronized (scripts) {
                scripts.remove(requestId);
            }
            final ValueCallback<String> callback = resultCallback;
            handler.post(new Runnable() {
                @Override public void run() {
                    callback.onReceiveValue("null");  // always JSON: apps parse it without a check (Open Grind)
                }
            });
            return;
        }
        send(WebView2Native.OP_SCRIPT, requestId, script, null, null, null, null);
    }

    @Override public void stopLoading() { send(WebView2Native.OP_HISTORY, 0, null, null, null, new int[] {4}, null); }
    @Override public void reload() { send(WebView2Native.OP_HISTORY, 0, null, null, null, new int[] {3}, null); }
    @Override public boolean canGoBack() { return canBack; }
    @Override public void goBack() { send(WebView2Native.OP_HISTORY, 0, null, null, null, new int[] {1}, null); }
    @Override public boolean canGoForward() { return canForward; }
    @Override public void goForward() { send(WebView2Native.OP_HISTORY, 0, null, null, null, new int[] {2}, null); }
    @Override public boolean canGoBackOrForward(int steps) {
        return steps == 0 || (steps == -1 && canBack) || (steps == 1 && canForward);
    }
    @Override public void goBackOrForward(int steps) {
        for (int i = 0; i < Math.abs(steps); i++) {
            if (steps < 0) {
                goBack();
            } else {
                goForward();
            }
        }
    }

    @Override public String getUrl() { return url; }
    @Override public String getOriginalUrl() { return originalUrl; }
    @Override public String getTitle() { return title; }
    @Override public int getProgress() { return progress; }
    @Override public int getContentHeight() { return contentHeight; }
    @Override public int getContentWidth() { return (int) (webView.getWidth() / scale); }

    // ------------------------------------------------------ JS interfaces
    @Override
    public void addJavascriptInterface(Object object, String name) {
        if (object == null || name == null) {
            return;
        }
        boolean annotated = context.getApplicationInfo().targetSdkVersion >= 17;
        Set<String> methods = new LinkedHashSet<>();
        for (Method m : object.getClass().getMethods()) {
            if (m.getDeclaringClass() == Object.class) {
                continue;
            }
            if (!annotated || m.isAnnotationPresent(JavascriptInterface.class)) {
                methods.add(m.getName());
            }
        }
        long scriptId = Engine.nextId();
        Long previous;
        synchronized (interfaces) {
            interfaces.put(name, object);
            previous = interfaceScripts.put(name, scriptId);
        }
        if (previous != null) {
            send(WebView2Native.OP_DOCUMENT_SCRIPT, previous, null, null, null, null, null);
        }
        // Visible from the next page load, in every frame, as on Android; each
        // call waits synchronously for the Java method's result.
        // A page's Content-Security-Policy governs its requests (on Android it
        // does not reach these calls): where it blocks the provider's address,
        // which happens before anything is sent, the call goes to the same path
        // under the page's own address, unless a service worker would get it.
        // Where that is blocked too, it goes as a prompt() the provider answers
        // itself (interfacePrompt), in parts.
        String script = "(function(){var B=" + JSONObject.quote(BRIDGE) + ",P=" + JSONObject.quote("/" + BRIDGE_PATH)
                + ",N=" + JSONObject.quote(name) + ",M=" + new JSONArray(methods).toString()
                + ",K=" + JSONObject.quote(promptKey) + ",Q=window.prompt"
                + ",X=window.XMLHttpRequest,U=null,o={};"
                + "function call(u,m,a){var x=new X();"
                + "x.open('POST',u+encodeURIComponent(N)+'/'+encodeURIComponent(m),false);"
                + "x.setRequestHeader('Content-Type','text/plain;charset=UTF-8');"
                + "x.send(a);return x.responseText;}"
                + "function own(){try{var s=navigator.serviceWorker;return /^https?:$/.test(location.protocol)"
                + "&&!(s&&s.controller)?location.protocol+'//'+location.host+P:null;}catch(e){return null;}}"
                + "function ask(m,a){var I=Math.random().toString(36).slice(2),i=0;"
                + "a=a.replace(/[\\u007f-\\uffff]/g,function(c){return '\\\\u'+('000'+c.charCodeAt(0).toString(16)).slice(-4);});"
                + "for(;a.length-i>" + PROMPT_PART + ";i+=" + PROMPT_PART + ")if(Q.call(window,K+'+'+I,a.substr(i," + PROMPT_PART + "))===null)return null;"
                + "return Q.call(window,K+'='+I+'/'+encodeURIComponent(N)+'/'+encodeURIComponent(m),a.substr(i));}"
                + "function other(m,a,e){var O=own(),t;"
                + "if(O&&O!==B)try{t=call(O,m,a);U=O;return t;}catch(x){}"
                + "t=ask(m,a);if(t===null)throw e;U=K;return t;}"
                + "M.forEach(function(m){o[m]=function(){"
                + "var a=JSON.stringify(Array.prototype.slice.call(arguments)),t;"
                + "if(U===K){t=ask(m,a);if(t===null)throw new Error('Not available now');}"
                + "else if(U)t=call(U,m,a);else try{t=call(B,m,a);U=B;}catch(e){t=other(m,a,e);}"
                + "var r=JSON.parse(t);if(r.e!==undefined)throw new Error(r.e);return r.u?undefined:r.v;};});"
                + "try{Object.defineProperty(window,N,{value:o,configurable:true,writable:true});}catch(e){window[N]=o;}})();";
        send(WebView2Native.OP_DOCUMENT_SCRIPT, scriptId, script, null, null, null, null);
    }

    @Override
    public void removeJavascriptInterface(String name) {
        Long scriptId;
        synchronized (interfaces) {
            interfaces.remove(name);
            scriptId = interfaceScripts.remove(name);
        }
        if (scriptId != null) {
            send(WebView2Native.OP_DOCUMENT_SCRIPT, scriptId, null, null, null, null, null);
        }
    }

    /**
     * AndroidX's WebViewCompat.addDocumentStartJavaScript: a script that runs
     * before the page's own, from the next page load, in every frame whose
     * origin a rule allows ("*", "https://host", "https://*.host", with a port
     * when it is not the scheme's own). The result removes it.
     */
    Runnable addDocumentStartScript(String script, String[] originRules) {
        final long scriptId = Engine.nextId();
        String condition = originCondition(originRules);
        send(WebView2Native.OP_DOCUMENT_SCRIPT, scriptId,
                condition == null ? script : "if(" + condition + "){\n" + script + "\n}", null, null, null, null);
        return new Runnable() {
            @Override public void run() {
                synchronized (View2.this) {
                    if (!created) {  // not sent yet: it never was
                        for (java.util.Iterator<Object[]> i = queued.iterator(); i.hasNext();) {
                            Object[] command = i.next();
                            if ((Integer) command[0] == WebView2Native.OP_DOCUMENT_SCRIPT && (Long) command[1] == scriptId) {
                                i.remove();
                            }
                        }
                        return;
                    }
                }
                send(WebView2Native.OP_DOCUMENT_SCRIPT, scriptId, null, null, null, null, null);
            }
        };
    }

    /** The JavaScript test of a frame's origin for these rules, or null when they allow every one. */
    static String originCondition(String[] rules) {
        StringBuilder out = new StringBuilder("false");
        for (String rule : rules == null ? new String[0] : rules) {
            if ("*".equals(rule)) {
                return null;
            }
            java.util.regex.Matcher m = java.util.regex.Pattern
                    .compile("([a-zA-Z][a-zA-Z0-9+.-]*)://(\\*\\.)?([^/:*?#@]*|\\[[0-9a-fA-F:.]+\\])(?::([0-9]{1,5}))?/?").matcher(rule == null ? "" : rule);
            if (!m.matches()) {
                throw new IllegalArgumentException("allowedOriginRules " + rule + " is invalid");
            }
            String scheme = m.group(1).toLowerCase(java.util.Locale.ROOT), host = m.group(3).toLowerCase(java.util.Locale.ROOT);
            String port = m.group(4) == null || "https".equals(scheme) && "443".equals(m.group(4))
                    || "http".equals(scheme) && "80".equals(m.group(4)) ? "" : m.group(4);
            if ("file".equals(scheme)) {  // files and assets are served under the provider's own origin
                out.append("||location.origin+'/'===").append(JSONObject.quote(Engine.ORIGIN));
                continue;
            }
            if (host.isEmpty()) {
                throw new IllegalArgumentException("allowedOriginRules " + rule + " is invalid");
            }
            out.append("||(location.protocol===").append(JSONObject.quote(scheme + ":"))
                    .append("&&location.port===").append(JSONObject.quote(port))
                    .append(m.group(2) == null ? "&&location.hostname===" + JSONObject.quote(host)
                            : "&&location.hostname.endsWith(" + JSONObject.quote("." + host) + ")").append(')');
        }
        return out.toString();
    }

    /** Where the called name starts in a JavaScript interface call's address (BRIDGE, or that path at a page's own address); -1 for another request. */
    static int bridgeAt(String target) {
        if (target == null) {
            return -1;
        }
        if (target.startsWith(BRIDGE)) {
            return BRIDGE.length();
        }
        int host = target.startsWith("http://") ? 7 : target.startsWith("https://") ? 8 : -1;
        int path = host < 0 ? -1 : target.indexOf('/', host);
        return path >= 0 && target.startsWith(BRIDGE_PATH, path + 1) ? path + 1 + BRIDGE_PATH.length() : -1;
    }

    private void bridgeCall(long requestId, String target, byte[] body) {
        String result = interfaceCall(target.substring(bridgeAt(target)), body == null ? "[]" : new String(body, StandardCharsets.UTF_8));
        respond(requestId, 200, "OK", "Content-Type: application/json; charset=utf-8\nAccess-Control-Allow-Origin: *\nCache-Control: no-store\n",
                result.getBytes(StandardCharsets.UTF_8));
    }

    /** Characters of a call in one prompt(): Chromium cuts a dialog's message at 10240, and could cut this text so. */
    private static final int PROMPT_PART = 8000;
    /** What one call may be in all, as a request's body is limited (8 MB). */
    private static final int PROMPT_MOST = 8 << 20;
    /** Not to be met by a page's own prompt(). A page that learns it can only make the calls it can make anyway. */
    private final String promptKey = BRIDGE_PATH + Long.toHexString(new SecureRandom().nextLong()) + "/";
    private final Map<String, StringBuilder> promptParts = new HashMap<>();  // the JavaBridge thread's

    /**
     * A JavaScript interface call that came as a prompt(), where the page's policy
     * lets no request through: "+id" with a part of the arguments, "=id/name/method"
     * with the last. False for a prompt of the page.
     */
    private boolean interfacePrompt(final long dialogId, final String message, final String text) {
        if (message == null || !message.startsWith(promptKey)) {
            return false;
        }
        Handler bridge = Engine.bridgeThread();
        if (bridge == null || message.length() == promptKey.length()) {
            answerDialog(dialogId, false, null);
            return true;
        }
        bridge.post(new Runnable() {
            @Override public void run() {
                boolean last = message.charAt(promptKey.length()) == '=';
                String rest = message.substring(promptKey.length() + 1);
                int slash = last ? rest.indexOf('/') : rest.length();
                String call = rest.substring(0, Math.max(slash, 0));
                StringBuilder parts = promptParts.remove(call);
                if (parts == null) {
                    parts = new StringBuilder();
                }
                parts.append(text == null ? "" : text);
                if (parts.length() > PROMPT_MOST || slash < 0) {
                    answerDialog(dialogId, false, null);
                } else if (last) {
                    answerDialog(dialogId, true, interfaceCall(rest.substring(slash + 1), parts.toString()));
                } else {
                    if (promptParts.size() >= 16) {
                        promptParts.clear();  // of pages that went away in the middle
                    }
                    promptParts.put(call, parts);
                    answerDialog(dialogId, true, "");
                }
            }
        });
        return true;
    }

    private void answerDialog(long dialogId, boolean ok, String text) {
        WebView2Native.command(id, WebView2Native.OP_DIALOG, dialogId, ok ? text : null, null, null, new int[] {ok ? 1 : 0}, null, 0);
    }

    /**
     * alert(), confirm(), prompt() and the question before a page is left: the
     * app's WebChromeClient decides, else Android's own dialog shows (as the
     * WebView of a phone: without a client, or outside an activity, cancelled).
     */
    private void jsDialog(final long dialogId, final int type, String page, String message, String text) {
        WebChromeClient to = chrome;
        if (to == null) {
            answerDialog(dialogId, false, null);
            return;
        }
        JsPromptResult result = new JsPromptResult(new JsResult.ResultReceiver() {
            private boolean done;

            @Override public void onJsResultComplete(JsResult r) {
                synchronized (this) {
                    if (done) {
                        return;
                    }
                    done = true;
                }
                String entered = type == JsDialogHelper.PROMPT ? ((JsPromptResult) r).getStringResult() : null;
                answerDialog(dialogId, r.getResult(), entered == null && type == JsDialogHelper.PROMPT ? "" : entered);
            }
        });
        String at = toAndroid(page);
        boolean handled;
        switch (type) {
            case JsDialogHelper.ALERT: handled = to.onJsAlert(webView, at, message, result); break;
            case JsDialogHelper.CONFIRM: handled = to.onJsConfirm(webView, at, message, result); break;
            case JsDialogHelper.PROMPT: handled = to.onJsPrompt(webView, at, message, text, result); break;
            default: handled = to.onJsBeforeUnload(webView, at, message, result); break;
        }
        if (handled) {
            return;
        }
        Context activity = context;
        while (activity instanceof ContextWrapper && !(activity instanceof Activity)) {
            activity = ((ContextWrapper) activity).getBaseContext();
        }
        if (activity instanceof Activity && webView.isAttachedToWindow() && !((Activity) activity).isFinishing()) {
            new JsDialogHelper(result, type, text, message, at).showDialog(activity);
        } else {
            result.cancel();
        }
    }

    /** Addresses whose certificate the app was asked about and refused, until the load ends. */
    private final java.util.Set<String> refused = new java.util.HashSet<>();

    /**
     * A certificate that is not good: the app decides, once; Android's own
     * WebViewClient says no. After a no the load ends without onReceivedError,
     * of which the app was told here.
     */
    private void certificate(final long errorId, String at, String pem, int status) {
        final String page = toAndroid(at);
        java.security.cert.X509Certificate certificate = null;
        try {
            certificate = (java.security.cert.X509Certificate) java.security.cert.CertificateFactory.getInstance("X.509")
                    .generateCertificate(new java.io.ByteArrayInputStream(pem.getBytes(java.nio.charset.StandardCharsets.US_ASCII)));
        } catch (java.security.cert.CertificateException | RuntimeException e) {
            System.err.println("ANDRODOS_WEBVIEW_CERTIFICATE unreadable " + e.getClass().getSimpleName());
        }
        SslErrorHandler answer = new SslErrorHandler() {
            private boolean done;

            private void answer(boolean go) {
                synchronized (this) {
                    if (done) {
                        return;
                    }
                    done = true;
                }
                if (!go) {
                    synchronized (refused) {
                        refused.add(page);
                    }
                }
                WebView2Native.command(id, WebView2Native.OP_CERTIFICATE, errorId, null, null, null, new int[] {go ? 1 : 0}, null, 0);
            }

            @Override public void proceed() {
                answer(true);
            }

            @Override public void cancel() {
                answer(false);
            }
        };
        if (certificate == null) {
            answer.cancel();
            return;
        }
        int error = status == 1 ? SslError.SSL_IDMISMATCH : status == 2 ? SslError.SSL_DATE_INVALID
                : status == 5 ? SslError.SSL_UNTRUSTED : SslError.SSL_INVALID;
        client.onReceivedSslError(webView, answer, new SslError(error, certificate, page));
    }

    /** {@code rest}: the object's name and the method's, encoded; {@code json}: the arguments. Its result, as the page's script reads it. */
    private String interfaceCall(String rest, String json) {
        int slash = rest.indexOf('/');
        String result;
        try {
            if (slash < 0) {
                throw new IllegalArgumentException("bad bridge call");
            }
            String name = Uri.decode(rest.substring(0, slash));
            String methodName = Uri.decode(rest.substring(slash + 1));
            Object object;
            synchronized (interfaces) {
                object = interfaces.get(name);
            }
            if (object == null) {
                throw new IllegalStateException("Object " + name + " is not injected");
            }
            JSONArray args = new JSONArray(json);
            boolean annotated = context.getApplicationInfo().targetSdkVersion >= 17;
            Method found = null;
            for (Method m : object.getClass().getMethods()) {
                if (m.getName().equals(methodName) && m.getParameterTypes().length == args.length()
                        && (!annotated || m.isAnnotationPresent(JavascriptInterface.class))) {
                    found = m;
                    break;
                }
            }
            if (found == null) {
                throw new NoSuchMethodException("Method not found");
            }
            Class<?>[] types = found.getParameterTypes();
            Object[] values = new Object[types.length];
            for (int i = 0; i < types.length; i++) {
                values[i] = convert(args.isNull(i) ? null : args.get(i), types[i]);
            }
            Object value;
            try {
                value = found.invoke(object, values);
            } catch (InvocationTargetException e) {
                Log.e(TAG, "Java exception in a JavaScript interface method", e.getCause());
                throw new IllegalStateException("Java exception was raised during method invocation");
            }
            JSONObject out = new JSONObject();
            if (found.getReturnType() == void.class) {
                out.put("u", 1);
            } else if (value == null) {
                out.put("v", JSONObject.NULL);
            } else if (value instanceof String || value instanceof Number || value instanceof Boolean) {
                out.put("v", value instanceof Character ? String.valueOf(value) : value);
            } else if (value instanceof Character) {
                out.put("v", String.valueOf(value));
            } else {
                out.put("v", JSONObject.NULL);
            }
            result = out.toString();
        } catch (Throwable e) {
            JSONObject out = new JSONObject();
            try {
                out.put("e", String.valueOf(e.getMessage()));
            } catch (org.json.JSONException ignored) {
                // a string always fits
            }
            result = out.toString();
        }
        return result;
    }

    private static Object convert(Object value, Class<?> type) {
        if (type == String.class) {
            return value == null ? null : String.valueOf(value);
        }
        if (type == boolean.class || type == Boolean.class) {
            return value instanceof Boolean ? value : Boolean.FALSE;
        }
        Number n = value instanceof Number ? (Number) value : Integer.valueOf(0);
        if (type == int.class || type == Integer.class) return n.intValue();
        if (type == long.class || type == Long.class) return n.longValue();
        if (type == double.class || type == Double.class) return n.doubleValue();
        if (type == float.class || type == Float.class) return n.floatValue();
        if (type == short.class || type == Short.class) return n.shortValue();
        if (type == byte.class || type == Byte.class) return n.byteValue();
        if (type == char.class || type == Character.class) return (char) n.intValue();
        return null;
    }

    // ------------------------------------------------------------ requests
    private void respond(long requestId, int status, String reason, String headers, byte[] body) {
        WebView2Native.command(id, WebView2Native.OP_RESPOND, requestId, reason, headers, null, new int[] {status}, body, 0);
    }

    private void proceed(long requestId) {
        WebView2Native.command(id, WebView2Native.OP_RESPOND, requestId, null, null, null, new int[] {0}, null, 0);
    }

    private static Map<String, String> headers(String lines) {
        Map<String, String> out = new HashMap<>();
        if (lines == null) {
            return out;
        }
        for (String line : lines.split("\n")) {
            int colon = line.indexOf(':');
            if (colon > 0) {
                out.put(line.substring(0, colon).trim(), line.substring(colon + 1).trim());
            }
        }
        return out;
    }

    private static String header(Map<String, String> headers, String name) {
        for (Map.Entry<String, String> e : headers.entrySet()) {
            if (e.getKey().equalsIgnoreCase(name)) {
                return e.getValue();
            }
        }
        return null;
    }

    private void request(final long requestId, final String target, final String method, final String headerLines,
            final int[] ints, final byte[] body) {
        if (bridgeAt(target) >= 0) {
            Handler bridge = Engine.bridgeThread();
            if (bridge == null) {
                proceed(requestId);
                return;
            }
            bridge.post(new Runnable() {
                @Override public void run() {
                    bridgeCall(requestId, target, body);
                }
            });
            return;
        }
        Handler io = Engine.ioThread();
        if (io == null) {
            proceed(requestId);
            return;
        }
        io.post(new Runnable() {
            @Override public void run() {
                try {
                    serve(requestId, target, method, headerLines, ints != null && ints.length > 1 && ints[1] != 0);
                } catch (Throwable e) {
                    Log.e(TAG, "Request " + target + " failed", e);
                    respond(requestId, 500, "Internal Error", "Content-Type: text/plain\n", new byte[0]);
                }
            }
        });
    }

    /** The page of this address is there, or the app loads the address itself: its document is not given again. */
    private void forget(String web, boolean servedOnly) {
        boolean changed = false;
        synchronized (this) {
            String at = web == null ? null : canonical(web);
            Object[] doc = at == null ? null : documents.get(at);
            if (doc != null && (!servedOnly || (Boolean) doc[3])) {
                int before = foreignDocuments();
                documents.remove(at);
                changed = foreignDocuments() != before;
            }
        }
        if (changed) {
            clientChanged();
        }
    }

    private void serve(long requestId, String target, String method, String headerLines, boolean document) throws IOException {
        // The document stays until its page is there (forget): of two loads of one address the
        // first may ask for it and be replaced, and the second asks again.
        Object[] doc = null;
        synchronized (this) {
            if (document && target != null) {
                doc = documents.get(canonical(target));
                if (doc != null) {
                    doc[3] = true;
                }
            }
        }
        if (doc != null) {
            respond(requestId, 200, "OK", "Content-Type: " + doc[1] + (doc[2] != null ? "; charset=" + doc[2] : "") + "\n", (byte[]) doc[0]);
            return;
        }
        Map<String, String> headers = headers(headerLines);
        String android = toAndroid(target);
        WebResourceResponse answer = null;
        try {
            answer = client.shouldInterceptRequest(webView, new Request(android, document, false, false, method, headers));
        } catch (Throwable e) {
            Log.e(TAG, "shouldInterceptRequest threw for " + android, e);
        }
        if (answer != null) {
            send(requestId, answer);
            return;
        }
        boolean ours = target.startsWith(Engine.ORIGIN) || target.startsWith("content:");
        if (!ours) {
            proceed(requestId);
            return;
        }
        // As Android's WebView: a web page cannot load the app's files or
        // content (only pages of the app's own files, data: pages and the app).
        String referer = header(headers, "Referer"), origin = header(headers, "Origin");
        boolean foreign = (referer != null && !referer.startsWith(Engine.ORIGIN) && !referer.startsWith("content:"))
                || (origin != null && !"null".equals(origin) && !(origin + "/").startsWith(Engine.ORIGIN) && !origin.startsWith("content:"));
        if (foreign) {
            respond(requestId, 403, "Forbidden", "Content-Type: text/plain\n", new byte[0]);
            return;
        }
        if (target.startsWith(ASSETS)) {
            String path = Uri.decode(stripQuery(target.substring(ASSETS.length())));
            try (InputStream in = context.getAssets().open(path)) {
                respond(requestId, 200, "OK", "Content-Type: " + mime(path) + "\n", read(in));
            } catch (IOException e) {
                respond(requestId, 404, "Not Found", "Content-Type: text/plain\n", new byte[0]);
            }
            return;
        }
        if (target.startsWith(RESOURCES)) {
            String path = Uri.decode(stripQuery(target.substring(RESOURCES.length())));
            int slash = path.indexOf('/');
            int dot = path.lastIndexOf('.');
            int resource = slash > 0 ? context.getResources().getIdentifier(
                    path.substring(slash + 1, dot > slash ? dot : path.length()), path.substring(0, slash), context.getPackageName()) : 0;
            if (resource == 0) {
                respond(requestId, 404, "Not Found", "Content-Type: text/plain\n", new byte[0]);
                return;
            }
            try (InputStream in = context.getResources().openRawResource(resource)) {
                respond(requestId, 200, "OK", "Content-Type: " + mime(path) + "\n", read(in));
            }
            return;
        }
        if (target.startsWith(FILES)) {
            File file = new File("/" + Uri.decode(stripQuery(target.substring(FILES.length()))));
            if (!settings.fileAccess() || !file.isFile()) {
                respond(requestId, settings.fileAccess() ? 404 : 403, settings.fileAccess() ? "Not Found" : "Forbidden",
                        "Content-Type: text/plain\n", new byte[0]);
                return;
            }
            try (InputStream in = new FileInputStream(file)) {
                respond(requestId, 200, "OK", "Content-Type: " + mime(file.getName()) + "\n", read(in));
            }
            return;
        }
        if (target.startsWith("content:")) {
            if (!settings.contentAccess()) {
                respond(requestId, 403, "Forbidden", "Content-Type: text/plain\n", new byte[0]);
                return;
            }
            Uri uri = Uri.parse(target);
            try (InputStream in = context.getContentResolver().openInputStream(uri)) {
                String type = context.getContentResolver().getType(uri);
                respond(requestId, 200, "OK", "Content-Type: " + (type != null ? type : mime(uri.getPath())) + "\n",
                        in != null ? read(in) : new byte[0]);
            } catch (Exception e) {
                respond(requestId, 404, "Not Found", "Content-Type: text/plain\n", new byte[0]);
            }
            return;
        }
        respond(requestId, 404, "Not Found", "Content-Type: text/plain\n", new byte[0]);
    }

    private void send(long requestId, WebResourceResponse answer) throws IOException {
        StringBuilder out = new StringBuilder();
        String mime = answer.getMimeType();
        if (mime != null) {
            out.append("Content-Type: ").append(mime);
            if (answer.getEncoding() != null) {
                out.append("; charset=").append(answer.getEncoding());
            }
            out.append('\n');
        }
        if (answer.getResponseHeaders() != null) {
            for (Map.Entry<String, String> e : answer.getResponseHeaders().entrySet()) {
                if (!"Content-Type".equalsIgnoreCase(e.getKey()) || mime == null) {
                    out.append(e.getKey()).append(": ").append(e.getValue()).append('\n');
                }
            }
        }
        InputStream data = answer.getData();
        byte[] body = data == null ? new byte[0] : read(data);
        int status = answer.getStatusCode() > 0 ? answer.getStatusCode() : (data == null ? 404 : 200);
        String reason = answer.getReasonPhrase() != null ? answer.getReasonPhrase() : (status == 200 ? "OK" : "Not Found");
        respond(requestId, status, reason, out.toString(), body);
    }

    private static String stripQuery(String path) {
        int at = path.indexOf('?');
        if (at >= 0) {
            path = path.substring(0, at);
        }
        at = path.indexOf('#');
        return at >= 0 ? path.substring(0, at) : path;
    }

    private static byte[] read(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buffer = new byte[65536];
        for (int n; (n = in.read(buffer)) > 0; ) {
            out.write(buffer, 0, n);
        }
        try {
            in.close();
        } catch (IOException ignored) {
            // already read
        }
        return out.toByteArray();
    }

    private static String mime(String path) {
        String name = path == null ? "" : path.toLowerCase(Locale.ROOT);
        int dot = name.lastIndexOf('.');
        String ext = dot >= 0 ? name.substring(dot + 1) : "";
        switch (ext) {
            case "html": case "htm": return "text/html";
            case "js": case "mjs": return "text/javascript";
            case "css": return "text/css";
            case "json": return "application/json";
            case "png": return "image/png";
            case "jpg": case "jpeg": return "image/jpeg";
            case "gif": return "image/gif";
            case "webp": return "image/webp";
            case "svg": return "image/svg+xml";
            case "txt": return "text/plain";
            case "xml": return "text/xml";
            case "wasm": return "application/wasm";
            case "woff": return "font/woff";
            case "woff2": return "font/woff2";
            case "ttf": return "font/ttf";
            case "mp3": return "audio/mpeg";
            case "mp4": return "video/mp4";
            default:
                String type = android.webkit.MimeTypeMap.getSingleton().getMimeTypeFromExtension(ext);
                return type != null ? type : "application/octet-stream";
        }
    }

    // -------------------------------------------------------------- events
    void event(final int kind, final long eventId, final String s1, final String s2, final String s3, final int[] ints, final byte[] bytes) {
        if (kind == WebView2Native.EVENT_REQUEST) {
            request(eventId, s1, s2, s3, ints, bytes);
            return;
        }
        if (kind == WebView2Native.EVENT_DIALOG) {
            final int type = ints != null && ints.length > 0 ? ints[0] : JsDialogHelper.ALERT;
            if (type == JsDialogHelper.PROMPT && interfacePrompt(eventId, s2, s3)) {
                return;
            }
            handler.post(new Runnable() {
                @Override public void run() {
                    if (destroyed) {
                        answerDialog(eventId, false, null);
                    } else {
                        jsDialog(eventId, type, s1, s2, s3);
                    }
                }
            });
            return;
        }
        if (kind == WebView2Native.EVENT_CERTIFICATE) {
            handler.post(new Runnable() {
                @Override public void run() {
                    if (destroyed) {
                        WebView2Native.command(id, WebView2Native.OP_CERTIFICATE, eventId, null, null, null, new int[] {0}, null, 0);
                    } else {
                        certificate(eventId, s1, s2, ints != null && ints.length > 0 ? ints[0] : 0);
                    }
                }
            });
            return;
        }
        handler.post(new Runnable() {
            @Override public void run() {
                if (!destroyed) {
                    uiEvent(kind, eventId, s1, s2, ints);
                }
            }
        });
    }

    private static int code(int status) {
        switch (status) {
            case 1: case 2: case 3: case 4: case 5: return WebViewClient.ERROR_FAILED_SSL_HANDSHAKE;
            case 6: case 9: case 10: case 11: case 12: return WebViewClient.ERROR_CONNECT;
            case 7: return WebViewClient.ERROR_TIMEOUT;
            case 13: return WebViewClient.ERROR_HOST_LOOKUP;
            case 15: return WebViewClient.ERROR_REDIRECT_LOOP;
            case 17: return WebViewClient.ERROR_AUTHENTICATION;
            case 18: return WebViewClient.ERROR_PROXY_AUTHENTICATION;
            default: return WebViewClient.ERROR_UNKNOWN;
        }
    }

    private static String description(int status) {
        switch (status) {
            case 1: return "net::ERR_CERT_COMMON_NAME_INVALID";
            case 2: return "net::ERR_CERT_DATE_INVALID";
            case 3: return "net::ERR_BAD_SSL_CLIENT_AUTH_CERT";
            case 4: return "net::ERR_CERT_REVOKED";
            case 5: return "net::ERR_CERT_INVALID";
            case 6: return "net::ERR_ADDRESS_UNREACHABLE";
            case 7: return "net::ERR_TIMED_OUT";
            case 8: return "net::ERR_INVALID_RESPONSE";
            case 9: return "net::ERR_CONNECTION_ABORTED";
            case 10: return "net::ERR_CONNECTION_RESET";
            case 11: return "net::ERR_INTERNET_DISCONNECTED";
            case 12: return "net::ERR_CONNECTION_REFUSED";
            case 13: return "net::ERR_NAME_NOT_RESOLVED";
            case 15: return "net::ERR_TOO_MANY_REDIRECTS";
            case 17: return "net::ERR_INVALID_AUTH_CREDENTIALS";
            case 18: return "net::ERR_PROXY_AUTH_UNSUPPORTED";
            default: return "net::ERR_FAILED";
        }
    }

    private void uiEvent(int kind, long eventId, String s1, String s2, int[] ints) {
        switch (kind) {
            case WebView2Native.EVENT_CREATED: {
                int hr = ints != null && ints.length > 0 ? ints[0] : -1;
                if (ints != null && ints.length > 1 && ints[1] > 0) {
                    scale = ints[1] / 1000f;
                }
                System.err.println("ANDRODOS_WEBVIEW_VIEW id=" + id + " controller hr=0x" + Integer.toHexString(hr) + " scale=" + scale);
                if (hr != 0) {
                    Engine.unavailable("controller-failed", null);
                }
                return;
            }
            case WebView2Native.EVENT_NAVIGATION_ASK: {
                String android = toAndroid(s1);
                boolean redirect = ints != null && ints.length > 0 && ints[0] != 0;
                boolean gesture = ints != null && ints.length > 1 && ints[1] != 0;
                boolean override = client.shouldOverrideUrlLoading(webView, new Request(android, true, redirect, gesture, "GET", null));
                if (!override) {
                    send(WebView2Native.OP_NAVIGATE, 0, s1, null, "GET", new int[] {1}, null);
                }
                return;
            }
            case WebView2Native.EVENT_NAVIGATION_STARTING:
                url = toAndroid(s1);
                return;
            case WebView2Native.EVENT_SOURCE:
                url = toAndroid(s1);
                return;
            case WebView2Native.EVENT_PAGE_STARTED:
                url = toAndroid(s1);
                client.onPageStarted(webView, url, null);
                return;
            case WebView2Native.EVENT_PAGE_FINISHED: {
                String page = toAndroid(s1);
                boolean success = ints != null && ints.length > 0 && ints[0] != 0;
                int status = ints != null && ints.length > 1 ? ints[1] : 0;
                int http = ints != null && ints.length > 2 ? ints[2] : 0;
                if (status != 14) {  // not one that another load replaced
                    forget(s1, true);
                }
                Request request = new Request(page, true, false, false, "GET", null);
                boolean told;
                synchronized (refused) {
                    told = refused.contains(page) && status >= 1 && status <= 5;
                    refused.clear();
                }
                if (http >= 400) {
                    client.onReceivedHttpError(webView, request, new WebResourceResponse("text/html", "utf-8", http,
                            "HTTP " + http, new HashMap<String, String>(), null));
                } else if (!success && status != 14 && !told) {
                    client.onReceivedError(webView, request, new Error(code(status), description(status)));
                }
                if (page != null) {
                    url = page;
                }
                client.onPageFinished(webView, url);
                // The page's height, for a WebView measured by its content.
                final long heightId = Engine.nextId();
                synchronized (scripts) {
                    scripts.put(heightId, new ValueCallback<String>() {
                        @Override public void onReceiveValue(String value) {
                            try {
                                int height = (int) Double.parseDouble(value);
                                if (height != contentHeight) {
                                    contentHeight = height;
                                    webView.requestLayout();
                                }
                            } catch (RuntimeException ignored) {
                                // no document
                            }
                        }
                    });
                }
                send(WebView2Native.OP_SCRIPT, heightId,
                        "Math.max(document.documentElement?document.documentElement.scrollHeight:0,document.body?document.body.scrollHeight:0)",
                        null, null, null, null);
                return;
            }
            case WebView2Native.EVENT_TITLE:
                title = s1;
                if (chrome != null) {
                    chrome.onReceivedTitle(webView, s1);
                }
                return;
            case WebView2Native.EVENT_LOADING:
                progress = ints != null && ints.length > 0 ? ints[0] : progress;
                if (chrome != null) {
                    chrome.onProgressChanged(webView, progress);
                }
                return;
            case WebView2Native.EVENT_HISTORY:
                canBack = ints != null && ints.length > 0 && ints[0] != 0;
                canForward = ints != null && ints.length > 1 && ints[1] != 0;
                return;
            case WebView2Native.EVENT_SCRIPT_RESULT: {
                ValueCallback<String> callback;
                synchronized (scripts) {
                    callback = scripts.remove(eventId);
                }
                if (callback != null) {
                    callback.onReceiveValue(s1 == null ? "null" : s1);
                }
                return;
            }
            case WebView2Native.EVENT_CONSOLE:
                console(s1, s2);
                return;
            case WebView2Native.EVENT_DOWNLOAD:
                if (download != null) {
                    long length = ints != null && ints.length > 0 ? ints[0] : -1;
                    String[] parts = s2 == null ? new String[0] : s2.split("\n", -1);
                    download.onDownloadStart(s1, settings.effectiveUserAgent(), parts.length > 1 ? parts[1] : "",
                            parts.length > 0 ? parts[0] : "", length);
                }
                return;
            case WebView2Native.EVENT_SCROLL:
                if (ints != null && ints.length > 3) {
                    pageWidth = ints[2];
                    pageHeight = ints[3];
                    pageScrolled(ints[0], ints[1]);
                }
                return;
            case WebView2Native.EVENT_NAVIGATE:
                navigate(ints != null && ints.length > 0 ? ints[0] : 0);
                return;
            case WebView2Native.EVENT_PROCESS_FAILED:
                Log.w(TAG, "WebView2 process failed: kind=" + (ints != null && ints.length > 0 ? ints[0] : -1));
                return;
            default:
                return;
        }
    }

    /**
     * The user went back or forward over the page (a swipe on the touchpad,
     * the mouse's side buttons, a key): the app's Back or Forward, as over the
     * rest of its window. Back is always the app's: it goes a page back when
     * the app says so. Android has no Forward button, so few apps know the
     * key: when this one does not, the page goes forward if it can.
     */
    private void navigate(int what) {
        try {
            Object untaken = Class.forName("com.androdos.host.HostWebViewRuntime").getMethod("navigate", View.class, long.class, int.class)
                    .invoke(null, webView, place, what);
            if (Boolean.TRUE.equals(untaken) && canGoForward()) {
                goForward();
            }
        } catch (ReflectiveOperationException | LinkageError e) {
            Log.w(TAG, "Back or Forward over the page: " + e);
        }
    }

    private void console(String json, String method) {
        if (json == null) {
            return;
        }
        String message;
        String source = "";
        int line = 0;
        ConsoleMessage.MessageLevel level = ConsoleMessage.MessageLevel.LOG;
        try {
            JSONObject p = new JSONObject(json);
            if ("Runtime.exceptionThrown".equals(method)) {
                JSONObject details = p.optJSONObject("exceptionDetails");
                JSONObject exception = details != null ? details.optJSONObject("exception") : null;
                message = "Uncaught " + (exception != null && exception.has("description") ? exception.optString("description")
                        : details != null ? details.optString("text") : "");
                if (details != null) {
                    source = details.optString("url");
                    line = details.optInt("lineNumber") + 1;
                }
                level = ConsoleMessage.MessageLevel.ERROR;
            } else {
                String type = p.optString("type");
                JSONArray args = p.optJSONArray("args");
                StringBuilder text = new StringBuilder();
                for (int i = 0; args != null && i < args.length(); i++) {
                    JSONObject arg = args.optJSONObject(i);
                    if (arg == null) {
                        continue;
                    }
                    if (text.length() > 0) {
                        text.append(' ');
                    }
                    text.append(arg.has("value") ? String.valueOf(arg.opt("value")) : arg.optString("description", arg.optString("type")));
                }
                message = text.toString();
                JSONObject trace = p.optJSONObject("stackTrace");
                JSONArray frames = trace != null ? trace.optJSONArray("callFrames") : null;
                JSONObject frame = frames != null && frames.length() > 0 ? frames.optJSONObject(0) : null;
                if (frame != null) {
                    source = frame.optString("url");
                    line = frame.optInt("lineNumber") + 1;
                }
                if ("error".equals(type) || "assert".equals(type)) level = ConsoleMessage.MessageLevel.ERROR;
                else if ("warning".equals(type)) level = ConsoleMessage.MessageLevel.WARNING;
                else if ("debug".equals(type)) level = ConsoleMessage.MessageLevel.DEBUG;
                else if ("info".equals(type)) level = ConsoleMessage.MessageLevel.TIP;
            }
        } catch (org.json.JSONException e) {
            return;
        }
        source = toAndroid(source);
        ConsoleMessage consoleMessage = new ConsoleMessage(message, source, line, level);
        boolean handled = chrome != null && chrome.onConsoleMessage(consoleMessage);
        if (!handled) {
            Log.i("chromium", "[INFO:CONSOLE(" + line + ")] \"" + message + "\", source: " + source + " (" + line + ")");
        }
    }

    // ------------------------------------------------------------ clients
    @Override public void setWebViewClient(WebViewClient client) {
        this.client = client != null ? client : new WebViewClient();
        clientChanged();
    }
    @Override public WebViewClient getWebViewClient() { return client; }
    @Override public void setWebChromeClient(WebChromeClient client) { chrome = client; }
    @Override public WebChromeClient getWebChromeClient() { return chrome; }
    @Override public void setDownloadListener(DownloadListener listener) { download = listener; }
    @Override public WebSettings getSettings() { return settings; }
    @Override public WebViewRenderProcess getWebViewRenderProcess() { return null; }
    @Override public void setWebViewRenderProcessClient(Executor executor, WebViewRenderProcessClient client) { renderClient = client; }
    @Override public WebViewRenderProcessClient getWebViewRenderProcessClient() { return renderClient; }

    @Override
    public void destroy() {
        synchronized (this) {
            if (destroyed) {
                return;
            }
            destroyed = true;
        }
        stopObserving();
        overlays.stop();
        WebView2Native.command(id, WebView2Native.OP_CLOSE, 0, null, null, null, null, null, 0);
        Engine.unregister(id);
    }

    // ------------------------------------------- not mapped (known gaps)
    @Override public void setHorizontalScrollbarOverlay(boolean overlay) {}
    @Override public void setVerticalScrollbarOverlay(boolean overlay) {}
    @Override public boolean overlayHorizontalScrollbar() { return true; }
    @Override public boolean overlayVerticalScrollbar() { return true; }
    @Override public int getVisibleTitleHeight() { return 0; }
    @Override public SslCertificate getCertificate() { return null; }
    @Override public void setCertificate(SslCertificate certificate) {}
    @Override public void savePassword(String host, String username, String password) {}
    @Override public void setHttpAuthUsernamePassword(String host, String realm, String username, String password) {}
    @Override public String[] getHttpAuthUsernamePassword(String host, String realm) { return null; }
    @Override public void setNetworkAvailable(boolean networkUp) {}
    @Override public WebBackForwardList saveState(Bundle outState) { return null; }
    @Override public boolean savePicture(Bundle b, File dest) { return false; }
    @Override public boolean restorePicture(Bundle b, File src) { return false; }
    @Override public WebBackForwardList restoreState(Bundle inState) { return null; }
    @Override public void saveWebArchive(String filename) {}
    @Override public void saveWebArchive(String basename, boolean autoname, ValueCallback<String> callback) {
        if (callback != null) {
            callback.onReceiveValue(null);
        }
    }
    @Override public boolean isPrivateBrowsingEnabled() { return false; }
    @Override public boolean pageUp(boolean top) { return false; }
    @Override public boolean pageDown(boolean bottom) { return false; }
    @Override public void insertVisualStateCallback(final long requestId, final WebView.VisualStateCallback callback) {
        if (callback != null) {
            handler.post(new Runnable() {
                @Override public void run() {
                    callback.onComplete(requestId);
                }
            });
        }
    }
    @Override public void clearView() {}
    @Override public Picture capturePicture() { return null; }
    @Override public PrintDocumentAdapter createPrintDocumentAdapter(String documentName) {
        throw new UnsupportedOperationException("Printing is not supported by the AndroDos WebView provider");
    }
    @Override public float getScale() { return scale; }
    @Override public void setInitialScale(int scaleInPercent) {}
    @Override public void invokeZoomPicker() {}
    @Override public WebView.HitTestResult getHitTestResult() { return new WebView.HitTestResult(); }
    @Override public void requestFocusNodeHref(Message hrefMsg) {
        if (hrefMsg != null) {
            hrefMsg.sendToTarget();
        }
    }
    @Override public void requestImageRef(Message msg) {
        if (msg != null) {
            msg.sendToTarget();
        }
    }
    @Override public Bitmap getFavicon() { return null; }
    @Override public String getTouchIconUrl() { return null; }
    @Override public void pauseTimers() {}
    @Override public void resumeTimers() {}
    @Override public void onPause() { paused = true; }
    @Override public void onResume() { paused = false; }
    @Override public boolean isPaused() { return paused; }
    @Override public void freeMemory() {}
    @Override public void clearCache(boolean includeDiskFiles) {}
    @Override public void clearFormData() {}
    @Override public void clearHistory() {}
    @Override public void clearSslPreferences() {
        WebView2Native.command(id, WebView2Native.OP_CERTIFICATE, 0, null, null, null, new int[] {0}, null, 0);
    }
    @Override public WebBackForwardList copyBackForwardList() {
        final String current = url, currentTitle = title;
        return new WebBackForwardList() {
            private final WebHistoryItem item = new WebHistoryItem() {
                @Override public int getId() { return 0; }
                @Override public String getUrl() { return current; }
                @Override public String getOriginalUrl() { return current; }
                @Override public String getTitle() { return currentTitle; }
                @Override public Bitmap getFavicon() { return null; }
                @Override protected WebHistoryItem clone() { return this; }
            };
            @Override public WebHistoryItem getCurrentItem() { return current != null ? item : null; }
            @Override public int getCurrentIndex() { return current != null ? 0 : -1; }
            @Override public WebHistoryItem getItemAtIndex(int index) { return index == 0 && current != null ? item : null; }
            @Override public int getSize() { return current != null ? 1 : 0; }
            @Override protected WebBackForwardList clone() { return this; }
        };
    }
    @Override public void setFindListener(WebView.FindListener listener) {}
    @Override public void findNext(boolean forward) {}
    @Override public int findAll(String find) { return 0; }
    @Override public void findAllAsync(String find) {}
    @Override public boolean showFindDialog(String text, boolean showIme) { return false; }
    @Override public void clearMatches() {}
    @Override public void documentHasImages(Message response) {
        if (response != null) {
            response.sendToTarget();
        }
    }
    @Override public void setPictureListener(WebView.PictureListener listener) {}
    @Override public WebMessagePort[] createWebMessageChannel() {
        throw new UnsupportedOperationException("Web message channels are not supported by the AndroDos WebView provider");
    }
    @Override public void postMessageToMainFrame(WebMessage message, Uri targetOrigin) {}
    @Override public void setMapTrackballToArrowKeys(boolean setMap) {}
    @Override public void flingScroll(int vx, int vy) {}
    @Override public View getZoomControls() { return null; }
    @Override public boolean canZoomIn() { return false; }
    @Override public boolean canZoomOut() { return false; }
    @Override public boolean zoomBy(float zoomFactor) { return false; }
    @Override public boolean zoomIn() { return false; }
    @Override public boolean zoomOut() { return false; }
    @Override public void dumpViewHierarchyWithProperties(BufferedWriter out, int level) {}
    @Override public View findHierarchyView(String className, int hashCode) { return null; }
    @Override public void setRendererPriorityPolicy(int rendererRequestedPriority, boolean waivedWhenNotVisible) {}
    @Override public int getRendererRequestedPriority() { return WebView.RENDERER_PRIORITY_IMPORTANT; }
    @Override public boolean getRendererPriorityWaivedWhenNotVisible() { return false; }
    @Override public ViewDelegate getViewDelegate() { return this; }
    @Override public ScrollDelegate getScrollDelegate() { return this; }
    @Override public void notifyFindDialogDismissed() {}

    // -------------------------------------------------------- view delegate
    private void observe() {
        if (observing) {
            return;
        }
        ViewTreeObserver observer = webView.getViewTreeObserver();
        observer.addOnPreDrawListener(preDraw);
        observer.addOnScrollChangedListener(scrolled);
        observer.addOnGlobalLayoutListener(laidOut);
        observing = true;
    }

    private void stopObserving() {
        if (!observing) {
            return;
        }
        ViewTreeObserver observer = webView.getViewTreeObserver();
        observer.removeOnPreDrawListener(preDraw);
        observer.removeOnScrollChangedListener(scrolled);
        observer.removeOnGlobalLayoutListener(laidOut);
        observing = false;
    }

    @Override public boolean shouldDelayChildPressedState() { return false; }
    @Override public void onProvideVirtualStructure(android.view.ViewStructure structure) {}
    @Override public AccessibilityNodeProvider getAccessibilityNodeProvider() { return null; }
    @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {}
    @Override public void onInitializeAccessibilityEvent(AccessibilityEvent event) {}
    @Override public boolean performAccessibilityAction(int action, Bundle arguments) {
        return access.super_performAccessibilityAction(action, arguments);
    }
    @Override public void setOverScrollMode(int mode) {}
    @Override public void setScrollBarStyle(int style) {}
    @Override public void onDrawVerticalScrollBar(Canvas canvas, Drawable scrollBar, int l, int t, int r, int b) {}
    @Override public void onOverScrolled(int scrollX, int scrollY, boolean clampedX, boolean clampedY) {}
    @Override public void onWindowVisibilityChanged(int visibility) { updateBounds(); }

    @Override
    public void onDraw(Canvas canvas) {
        if (Overlays.painting) {
            canvas.drawColor(Overlays.PAGE);
            return;
        }
        if (!unavailable) {
            return;  // the WebView2 child window shows the page
        }
        // No WebView2 runtime the engine admits: what is missing, in the app's language.
        canvas.drawColor(0xFFF4F4F4);
        String language = context.getResources().getConfiguration().getLocales().isEmpty() ? "en"
                : context.getResources().getConfiguration().getLocales().get(0).getLanguage();
        String reason = Engine.reason();
        boolean install = "no-runtime".equals(reason) || "runtime-too-old".equals(reason);
        String text;
        if ("iw".equals(language) || "he".equals(language)) {
            text = install ? "התוכן הזה דורש את Microsoft Edge WebView2 Runtime. יש להתקין או לעדכן אותו מ-Microsoft ולהפעיל את האפליקציה מחדש."
                    : "רכיב התצוגה של דפי האינטרנט אינו זמין (" + reason + ").";
        } else if ("fr".equals(language)) {
            text = install ? "Ce contenu nécessite Microsoft Edge WebView2 Runtime. Installez-le ou mettez-le à jour depuis Microsoft, puis relancez l'application."
                    : "L'affichage des pages web n'est pas disponible (" + reason + ").";
        } else {
            text = install ? "This content needs the Microsoft Edge WebView2 Runtime. Install or update it from Microsoft, then restart the app."
                    : "Web content is not available (" + reason + ").";
        }
        TextPaint paint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        paint.setColor(0xFF202020);
        paint.setTextSize(16 * context.getResources().getDisplayMetrics().density);
        int width = Math.max(1, webView.getWidth() - 32);
        StaticLayout layout = StaticLayout.Builder.obtain(text, 0, text.length(), paint, width)
                .setAlignment(Layout.Alignment.ALIGN_NORMAL).build();
        canvas.save();
        canvas.translate(16, 16);
        layout.draw(canvas);
        canvas.restore();
    }

    @Override public void setLayoutParams(ViewGroup.LayoutParams layoutParams) { access.super_setLayoutParams(layoutParams); }
    @Override public boolean performLongClick() { return access.super_performLongClick(); }
    @Override public void onConfigurationChanged(Configuration newConfig) {}

    @Override
    public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        if (unavailable) {
            return null;
        }
        outAttrs.inputType = android.text.InputType.TYPE_CLASS_TEXT;
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_ACTION_NONE;
        // Text from the input method goes into the page's focused element
        // (Chromium's IME commit), as Android's WebView's input connection does.
        return new BaseInputConnection(webView, false) {
            @Override public boolean commitText(CharSequence text, int newCursorPosition) {
                composing = null;
                insert(text == null ? "" : text.toString());
                return true;
            }
            @Override public boolean setComposingText(CharSequence text, int newCursorPosition) {
                String value = text == null ? "" : text.toString();
                composing = value;
                JSONObject p = new JSONObject();
                try {
                    p.put("text", value).put("selectionStart", value.length()).put("selectionEnd", value.length());
                } catch (org.json.JSONException ignored) {
                    return false;
                }
                input("Input.imeSetComposition", p);
                return true;
            }
            @Override public boolean finishComposingText() {
                if (composing != null) {
                    String value = composing;
                    composing = null;
                    insert(value);
                }
                return true;
            }
            @Override public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                for (int i = 0; i < beforeLength; i++) {
                    key(KeyEvent.KEYCODE_DEL, true);
                    key(KeyEvent.KEYCODE_DEL, false);
                }
                for (int i = 0; i < afterLength; i++) {
                    key(KeyEvent.KEYCODE_FORWARD_DEL, true);
                    key(KeyEvent.KEYCODE_FORWARD_DEL, false);
                }
                return true;
            }
            @Override public boolean sendKeyEvent(KeyEvent event) {
                return dispatchKeyEvent(event);
            }
        };
    }

    private void insert(String text) {
        JSONObject p = new JSONObject();
        try {
            p.put("text", text);
        } catch (org.json.JSONException ignored) {
            return;
        }
        input("Input.insertText", p);
    }

    /** Non-text keys as DOM key events (text arrives through the input connection). */
    private boolean key(int keyCode, boolean down) {
        String key, code;
        int vk;
        String text = null;
        switch (keyCode) {
            case KeyEvent.KEYCODE_DEL: key = "Backspace"; code = "Backspace"; vk = 8; break;
            case KeyEvent.KEYCODE_FORWARD_DEL: key = "Delete"; code = "Delete"; vk = 46; break;
            case KeyEvent.KEYCODE_ENTER: case KeyEvent.KEYCODE_NUMPAD_ENTER: key = "Enter"; code = "Enter"; vk = 13; text = "\r"; break;
            case KeyEvent.KEYCODE_TAB: key = "Tab"; code = "Tab"; vk = 9; break;
            case KeyEvent.KEYCODE_ESCAPE: key = "Escape"; code = "Escape"; vk = 27; break;
            case KeyEvent.KEYCODE_DPAD_LEFT: key = "ArrowLeft"; code = "ArrowLeft"; vk = 37; break;
            case KeyEvent.KEYCODE_DPAD_UP: key = "ArrowUp"; code = "ArrowUp"; vk = 38; break;
            case KeyEvent.KEYCODE_DPAD_RIGHT: key = "ArrowRight"; code = "ArrowRight"; vk = 39; break;
            case KeyEvent.KEYCODE_DPAD_DOWN: key = "ArrowDown"; code = "ArrowDown"; vk = 40; break;
            case KeyEvent.KEYCODE_MOVE_HOME: key = "Home"; code = "Home"; vk = 36; break;
            case KeyEvent.KEYCODE_MOVE_END: key = "End"; code = "End"; vk = 35; break;
            case KeyEvent.KEYCODE_PAGE_UP: key = "PageUp"; code = "PageUp"; vk = 33; break;
            case KeyEvent.KEYCODE_PAGE_DOWN: key = "PageDown"; code = "PageDown"; vk = 34; break;
            default: return false;
        }
        JSONObject p = new JSONObject();
        try {
            p.put("type", down ? (text != null ? "keyDown" : "rawKeyDown") : "keyUp").put("key", key).put("code", code)
                    .put("windowsVirtualKeyCode", vk).put("nativeVirtualKeyCode", vk);
            if (down && text != null) {
                p.put("text", text).put("unmodifiedText", text);
            }
        } catch (org.json.JSONException ignored) {
            return false;
        }
        input("Input.dispatchKeyEvent", p);
        return true;
    }

    @Override public boolean onDragEvent(DragEvent event) { return false; }
    @Override public boolean onKeyMultiple(int keyCode, int repeatCount, KeyEvent event) { return false; }
    @Override public boolean onKeyDown(int keyCode, KeyEvent event) { return false; }
    @Override public boolean onKeyUp(int keyCode, KeyEvent event) { return false; }

    @Override
    public void onAttachedToWindow() {
        observe();
        updateBounds();
    }

    @Override
    public void onDetachedFromWindow() {
        stopObserving();
        overlays.stop();
        hide();
    }

    @Override public void onVisibilityChanged(View changedView, int visibility) { updateBounds(); }
    @Override public void onWindowFocusChanged(boolean hasWindowFocus) {
        if (webView.hasFocus()) {
            send(WebView2Native.OP_FOCUS, 0, null, null, null, new int[] {hasWindowFocus ? 1 : 0}, null);
        }
        handler.removeCallbacks(coverCheck);
        coverChecks = 10;
        handler.post(coverCheck);
    }
    @Override public void onFocusChanged(boolean focused, int direction, Rect previouslyFocusedRect) {
        send(WebView2Native.OP_FOCUS, 0, null, null, null, new int[] {focused ? 1 : 0}, null);
    }
    @Override public boolean setFrame(int left, int top, int right, int bottom) { return access.super_setFrame(left, top, right, bottom); }
    @Override public void onSizeChanged(int w, int h, int ow, int oh) { updateBounds(); }

    /** The view scrolled: the page did (scrolled), or the app asked it to. */
    @Override public void onScrollChanged(int l, int t, int oldl, int oldt) {
        if (pageScrolls || unavailable) {
            return;
        }
        evaluateJavaScript("(function(x,y){var e=document.scrollingElement;if(!e)return '';var r=devicePixelRatio,"
                + "w=getComputedStyle(e).direction=='rtl'?e.scrollWidth-e.clientWidth:0;"
                + "scrollTo({left:x/r-w,top:y/r,behavior:'instant'});"
                + "return Math.round((e.scrollLeft+w)*r)+' '+Math.round(e.scrollTop*r)})(" + l + "," + t + ")", new ValueCallback<String>() {
            @Override public void onReceiveValue(String value) {
                String[] at = value == null ? new String[0] : value.replace("\"", "").split(" ");
                if (at.length == 2) {  // no further than the page goes
                    pageScrolled(Integer.parseInt(at[0]), Integer.parseInt(at[1]));
                }
            }
        });
    }

    /** While the page's own scrolling is told to the view. */
    private boolean pageScrolls;
    private int pageWidth, pageHeight;

    /**
     * The page scrolled: the view has its position, as Android's WebView does.
     * Apps move their own bars and pictures over the page by it, and a list
     * that is pulled to refresh asks whether the page is at its top.
     */
    private void pageScrolled(int x, int y) {
        pageScrolls = true;
        try {
            access.super_scrollTo(Math.max(0, x), Math.max(0, y));
        } finally {
            pageScrolls = false;
        }
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (!unavailable && (event.getAction() == KeyEvent.ACTION_DOWN || event.getAction() == KeyEvent.ACTION_UP)
                && key(event.getKeyCode(), event.getAction() == KeyEvent.ACTION_DOWN)) {
            return true;
        }
        return access.super_dispatchKeyEvent(event);
    }

    private void mouse(String type, MotionEvent event, String button, int buttons) {
        JSONObject p = new JSONObject();
        try {
            p.put("type", type).put("x", event.getX() / scale).put("y", event.getY() / scale).put("button", button)
                    .put("buttons", buttons).put("clickCount", "mouseMoved".equals(type) ? 0 : 1).put("pointerType", "mouse");
        } catch (org.json.JSONException ignored) {
            return;
        }
        input("Input.dispatchMouseEvent", p);
    }

    /**
     * Android's touch and mouse events for the view (the window's input path)
     * reach the page as trusted input (Chromium's input pipeline through the
     * DevTools protocol); real mouse and keyboard input on the WebView2 child
     * window reaches it directly.
     */
    @Override
    public boolean onTouchEvent(MotionEvent ev) {
        if (unavailable) {
            return false;
        }
        switch (ev.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                if (!webView.hasFocus()) {
                    webView.requestFocus();
                }
                mouse("mousePressed", ev, "left", 1);
                return true;
            case MotionEvent.ACTION_MOVE:
                mouse("mouseMoved", ev, "left", 1);
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                mouse("mouseReleased", ev, "left", 0);
                return true;
            default:
                return true;
        }
    }

    @Override
    public boolean onHoverEvent(MotionEvent event) {
        if (unavailable) {
            return false;
        }
        if (event.getActionMasked() == MotionEvent.ACTION_HOVER_MOVE || event.getActionMasked() == MotionEvent.ACTION_HOVER_ENTER) {
            mouse("mouseMoved", event, "none", 0);
        }
        return true;
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        if (!unavailable && event.getActionMasked() == MotionEvent.ACTION_SCROLL) {
            JSONObject p = new JSONObject();
            try {
                p.put("type", "mouseWheel").put("x", event.getX() / scale).put("y", event.getY() / scale)
                        .put("deltaX", -event.getAxisValue(MotionEvent.AXIS_HSCROLL) * 100)
                        .put("deltaY", -event.getAxisValue(MotionEvent.AXIS_VSCROLL) * 100);
            } catch (org.json.JSONException ignored) {
                return false;
            }
            input("Input.dispatchMouseEvent", p);
            return true;
        }
        return access.super_onGenericMotionEvent(event);
    }

    @Override public boolean onTrackballEvent(MotionEvent ev) { return false; }
    @Override public boolean requestFocus(int direction, Rect previouslyFocusedRect) { return access.super_requestFocus(direction, previouslyFocusedRect); }

    @Override
    public void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        int width = View.MeasureSpec.getMode(widthMeasureSpec) == View.MeasureSpec.UNSPECIFIED
                ? webView.getMinimumWidth() : View.MeasureSpec.getSize(widthMeasureSpec);
        int content = (int) (contentHeight * scale);
        int mode = View.MeasureSpec.getMode(heightMeasureSpec);
        int height = mode == View.MeasureSpec.EXACTLY ? View.MeasureSpec.getSize(heightMeasureSpec)
                : mode == View.MeasureSpec.AT_MOST ? Math.min(View.MeasureSpec.getSize(heightMeasureSpec), Math.max(content, View.MeasureSpec.getSize(heightMeasureSpec)))
                : content;
        access.setMeasuredDimension(width, height);
    }

    @Override public boolean requestChildRectangleOnScreen(View child, Rect rect, boolean immediate) { return false; }
    @Override public void setBackgroundColor(int color) {
        background = color;
        updateBackground();
    }

    /** What the app asked for behind the page (Android's default is white), and what the page's window has. */
    private int background = Color.WHITE, shownBackground = Color.WHITE;
    private Bitmap pixel;

    /**
     * Behind a page without a background of its own is the WebView's colour, and
     * where that is transparent the views under it (AntennaPod's show notes). The
     * page is a window of Windows' over the app's, and what Windows keeps under a
     * window that draws nothing is an old picture: the page gets the colour the
     * view's parents have there instead.
     */
    private void updateBackground() {
        int color = background;
        if (Color.alpha(color) != 255) {
            if (!webView.isAttachedToWindow()) {
                return;  // updateBounds comes back here when it has a place
            }
            color = over(color, behind());
        }
        if (color != shownBackground) {
            shownBackground = color;
            send(WebView2Native.OP_BACKGROUND, 0, null, null, null, new int[] {color}, null);
        }
    }

    /** The backgrounds of the window and of the view's parents, one over the other, at the view's middle. */
    private int behind() {
        List<View> parents = new ArrayList<>();
        for (ViewParent parent = webView.getParent(); parent instanceof View; parent = parent.getParent()) {
            parents.add(0, (View) parent);
        }
        int[] at = new int[2];
        webView.getLocationInWindow(at);
        int x = at[0] + webView.getWidth() / 2, y = at[1] + webView.getHeight() / 2;
        int color = Color.WHITE;
        if (pixel == null) {
            pixel = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);
        }
        Canvas canvas = new Canvas(pixel);
        for (View parent : parents) {
            Drawable drawable = parent.getBackground();
            if (drawable == null) {
                continue;
            }
            if (drawable.getBounds().isEmpty()) {  // not drawn yet
                drawable.setBounds(0, 0, parent.getWidth(), parent.getHeight());
            }
            pixel.eraseColor(Color.TRANSPARENT);
            parent.getLocationInWindow(at);
            int saved = canvas.save();
            canvas.translate(at[0] - x, at[1] - y);
            try {
                drawable.draw(canvas);
            } catch (RuntimeException e) {
                Log.w(TAG, "A background that is drawn only by the GPU: " + e);
            }
            canvas.restoreToCount(saved);
            color = over(pixel.getPixel(0, 0), color);
        }
        return color;
    }

    /** {@code top} over the opaque {@code bottom}. */
    private static int over(int top, int bottom) {
        int a = Color.alpha(top);
        return Color.rgb((Color.red(top) * a + Color.red(bottom) * (255 - a) + 127) / 255,
                (Color.green(top) * a + Color.green(bottom) * (255 - a) + 127) / 255,
                (Color.blue(top) * a + Color.blue(bottom) * (255 - a) + 127) / 255);
    }

    @Override public void setLayerType(int layerType, Paint paint) {}
    @Override public void preDispatchDraw(Canvas canvas) {}
    @Override public void onStartTemporaryDetach() {}
    @Override public void onFinishTemporaryDetach() {}
    @Override public void onActivityResult(int requestCode, int resultCode, Intent data) {}
    @Override public Handler getHandler(Handler originalHandler) { return originalHandler; }
    @Override public View findFocus(View originalFocusedView) { return originalFocusedView; }
    @Override public boolean onCheckIsTextEditor() { return !unavailable; }

    // ------------------------------------------------------ scroll delegate
    @Override public int computeHorizontalScrollRange() { return Math.max(webView.getWidth(), pageWidth); }
    @Override public int computeHorizontalScrollOffset() { return webView.getScrollX(); }
    @Override public int computeVerticalScrollRange() { return Math.max(webView.getHeight(), pageHeight); }
    @Override public int computeVerticalScrollOffset() { return webView.getScrollY(); }
    @Override public int computeVerticalScrollExtent() { return webView.getHeight(); }
    @Override public void computeScroll() {}

    // ------------------------------------------------------ request objects
    static final class Request implements WebResourceRequest {
        private final Uri url;
        private final boolean mainFrame, redirect, gesture;
        private final String method;
        private final Map<String, String> headers;

        Request(String url, boolean mainFrame, boolean redirect, boolean gesture, String method, Map<String, String> headers) {
            this.url = url == null ? Uri.EMPTY : Uri.parse(url);
            this.mainFrame = mainFrame;
            this.redirect = redirect;
            this.gesture = gesture;
            this.method = method == null ? "GET" : method;
            this.headers = headers == null ? new HashMap<String, String>() : headers;
        }

        @Override public Uri getUrl() { return url; }
        @Override public boolean isForMainFrame() { return mainFrame; }
        @Override public boolean isRedirect() { return redirect; }
        @Override public boolean hasGesture() { return gesture; }
        @Override public String getMethod() { return method; }
        @Override public Map<String, String> getRequestHeaders() { return headers; }
    }

    static final class Error extends WebResourceError {
        private final int code;
        private final String description;

        Error(int code, String description) {
            this.code = code;
            this.description = description;
        }

        @Override public int getErrorCode() { return code; }
        @Override public CharSequence getDescription() { return description; }
    }
}
