// SPDX-License-Identifier: Apache-2.0
package com.androdos.webview;

import android.app.Application;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.net.Uri;
import android.webkit.CookieManager;
import android.webkit.GeolocationPermissions;
import android.webkit.ServiceWorkerClient;
import android.webkit.ServiceWorkerController;
import android.webkit.ServiceWorkerWebSettings;
import android.webkit.TokenBindingService;
import android.webkit.TracingConfig;
import android.webkit.TracingController;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebIconDatabase;
import android.webkit.WebStorage;
import android.webkit.WebView;
import android.webkit.WebViewDatabase;
import android.webkit.WebViewDelegate;
import android.webkit.WebViewFactory;
import android.webkit.WebViewFactoryProvider;
import android.webkit.WebViewProvider;

import java.io.OutputStream;
import java.util.List;
import java.util.concurrent.Executor;

/**
 * The AndroDos {@code WebViewFactoryProvider} (art/framework/WEBVIEW-HOST.md):
 * reached only through the original {@code WebViewFactory.getProvider()},
 * which loaded this package's code and resources into the app and this
 * package's library through {@code WebViewLibraryLoader}. Each
 * {@code android.webkit.WebView} gets a {@link View2} over one Microsoft Edge
 * WebView2 controller.
 */
public final class Provider implements WebViewFactoryProvider {
    private static WebViewDelegate delegate;
    private final Statics statics = new Statics();
    private final Cookies cookies = new Cookies();

    private Provider() {}

    /** Called by the factory class's create(WebViewDelegate): records how it was reached. */
    public static WebViewFactoryProvider create(WebViewDelegate webViewDelegate, String entry) {
        if (webViewDelegate == null) {
            throw new IllegalArgumentException("WebViewDelegate required");
        }
        synchronized (Provider.class) {
            delegate = webViewDelegate;
        }
        Application application = webViewDelegate.getApplication();
        Engine.init(application);
        StringBuilder caller = new StringBuilder();
        StackTraceElement[] stack = new Throwable().getStackTrace();
        // Frames joined by " <- " (a method name such as <init> holds '<').
        for (int i = 1; i < stack.length && i < 40; i++) {
            if (caller.length() > 0) {
                caller.append(" <- ");
            }
            caller.append(stack[i].getClassName()).append('.').append(stack[i].getMethodName());
        }
        // The provider's resources, added to the app's AssetManager as a shared
        // library by WebViewFactory (Resources.registerResourcePaths): found
        // under the package id the app's AssetManager assigned to them.
        String resources;
        try {
            int packageId = webViewDelegate.getPackageId(application.getResources(), "com.androdos.webview");
            int id = (packageId << 24) | (R.string.androdos_webview_name & 0x00ffffff);
            resources = "package_id=0x" + Integer.toHexString(packageId) + " name=" + application.getResources().getString(id);
        } catch (Throwable e) {
            resources = "error=" + e;
        }
        PackageInfo loaded = WebViewFactory.getLoadedPackageInfo();
        System.err.println("ANDRODOS_WEBVIEW_PROVIDER create entry=" + entry + " delegate=" + webViewDelegate.getClass().getName()
                + " package=" + (loaded != null ? loaded.packageName + "@" + loaded.getLongVersionCode() : "null")
                + " loader=" + Provider.class.getClassLoader().getClass().getName()
                + " multiprocess=" + webViewDelegate.isMultiProcessEnabled()
                + " resources=[" + resources + "] caller=" + caller);
        return new Provider();
    }

    static String dataDirectorySuffix() {
        synchronized (Provider.class) {
            return delegate != null ? delegate.getDataDirectorySuffix() : null;
        }
    }

    @Override
    public Statics getStatics() {
        return statics;
    }

    @Override
    public WebViewProvider createWebView(WebView webView, WebView.PrivateAccess privateAccess) {
        return new View2(webView, privateAccess);
    }

    @Override
    public GeolocationPermissions getGeolocationPermissions() {
        return new GeolocationPermissions();
    }

    @Override
    public CookieManager getCookieManager() {
        return cookies;
    }

    @Override
    public TokenBindingService getTokenBindingService() {
        return null;
    }

    @Override
    public TracingController getTracingController() {
        return new TracingController() {
            @Override public void start(TracingConfig tracingConfig) {}
            @Override public boolean stop(OutputStream outputStream, Executor executor) { return false; }
            @Override public boolean isTracing() { return false; }
        };
    }

    @Override
    public ServiceWorkerController getServiceWorkerController() {
        final ServiceWorkerWebSettings settings = new ServiceWorkerWebSettings() {
            private int cacheMode = android.webkit.WebSettings.LOAD_DEFAULT;
            private boolean content = true, file, network = true;
            @Override public void setCacheMode(int mode) { cacheMode = mode; }
            @Override public int getCacheMode() { return cacheMode; }
            @Override public void setAllowContentAccess(boolean allow) { content = allow; }
            @Override public boolean getAllowContentAccess() { return content; }
            @Override public void setAllowFileAccess(boolean allow) { file = allow; }
            @Override public boolean getAllowFileAccess() { return file; }
            @Override public void setBlockNetworkLoads(boolean flag) { network = !flag; }
            @Override public boolean getBlockNetworkLoads() { return !network; }
        };
        return new ServiceWorkerController() {
            @Override public ServiceWorkerWebSettings getServiceWorkerWebSettings() { return settings; }
            @Override public void setServiceWorkerClient(ServiceWorkerClient client) {}
        };
    }

    @Override
    public WebIconDatabase getWebIconDatabase() {
        return new WebIconDatabase() {
            @Override public void open(String path) {}
            @Override public void close() {}
            @Override public void removeAllIcons() {}
            @Override public void requestIconForPageUrl(String url, IconListener listener) {}
            @Override public void bulkRequestIconForPageUrl(android.content.ContentResolver cr, String where, IconListener listener) {}
            @Override public void retainIconForPageUrl(String url) {}
            @Override public void releaseIconForPageUrl(String url) {}
        };
    }

    @Override
    public WebStorage getWebStorage() {
        return new WebStorage();
    }

    @Override
    public WebViewDatabase getWebViewDatabase(Context context) {
        return new WebViewDatabase() {
            @Override public boolean hasUsernamePassword() { return false; }
            @Override public void clearUsernamePassword() {}
            @Override public boolean hasHttpAuthUsernamePassword() { return false; }
            @Override public void clearHttpAuthUsernamePassword() {}
            @Override public void setHttpAuthUsernamePassword(String host, String realm, String username, String password) {}
            @Override public String[] getHttpAuthUsernamePassword(String host, String realm) { return null; }
            @Override public boolean hasFormData() { return false; }
            @Override public void clearFormData() {}
        };
    }

    @Override
    public ClassLoader getWebViewClassLoader() {
        return Provider.class.getClassLoader();
    }

    static final class Statics implements WebViewFactoryProvider.Statics {
        @Override public String findAddress(String addr) { return null; }
        @Override public String getDefaultUserAgent(Context context) { return Engine.defaultUserAgent(context); }
        @Override public void freeMemoryForTests() {}
        @Override public void setWebContentsDebuggingEnabled(boolean enable) {}
        @Override public void clearClientCertPreferences(Runnable onCleared) {
            if (onCleared != null) {
                onCleared.run();
            }
        }
        @Override public void enableSlowWholeDocumentDraw() {}
        @Override public Uri[] parseFileChooserResult(int resultCode, Intent intent) {
            if (resultCode != android.app.Activity.RESULT_OK || intent == null) {
                return null;
            }
            if (intent.getClipData() != null) {
                Uri[] uris = new Uri[intent.getClipData().getItemCount()];
                for (int i = 0; i < uris.length; i++) {
                    uris[i] = intent.getClipData().getItemAt(i).getUri();
                }
                return uris;
            }
            return intent.getData() != null ? new Uri[] {intent.getData()} : null;
        }
        // Safe browsing is the runtime's own (Microsoft Defender SmartScreen).
        @Override public void initSafeBrowsing(Context context, ValueCallback<Boolean> callback) {
            if (callback != null) {
                callback.onReceiveValue(Boolean.TRUE);
            }
        }
        @Override public void setSafeBrowsingWhitelist(List<String> hosts, ValueCallback<Boolean> callback) {
            if (callback != null) {
                callback.onReceiveValue(Boolean.TRUE);
            }
        }
        @Override public Uri getSafeBrowsingPrivacyPolicyUrl() {
            return Uri.parse("https://privacy.microsoft.com/privacystatement");
        }
    }

    /** android.webkit.CookieManager over the WebView2 profile's cookie manager. */
    static final class Cookies extends CookieManager {
        private volatile boolean accept = true, file;

        @Override public void setAcceptCookie(boolean value) { accept = value; }
        @Override public boolean acceptCookie() { return accept; }
        @Override public void setAcceptThirdPartyCookies(WebView webview, boolean value) {
            if (webview != null) {
                webview.getSettings();
            }
        }
        @Override public boolean acceptThirdPartyCookies(WebView webview) { return false; }
        @Override public void setCookie(String url, String value) {
            Engine.cookie(1, url, value, false, null, true);
        }
        @Override public void setCookie(String url, String value, ValueCallback<Boolean> callback) {
            Engine.cookie(1, url, value, false, callback, true);
        }
        @Override public String getCookie(String url) {
            String value = Engine.cookie(2, url, null, true, null, false);
            return value == null || value.isEmpty() ? null : value;
        }
        @Override public String getCookie(String url, boolean privateBrowsing) {
            return getCookie(url);
        }
        @Override public void removeSessionCookie() { Engine.cookie(4, null, null, false, null, true); }
        @Override public void removeSessionCookies(ValueCallback<Boolean> callback) { Engine.cookie(4, null, null, false, callback, true); }
        @Override public void removeAllCookie() { Engine.cookie(3, null, null, false, null, true); }
        @Override public void removeAllCookies(ValueCallback<Boolean> callback) { Engine.cookie(3, null, null, false, callback, true); }
        @Override public boolean hasCookies() { return "1".equals(Engine.cookie(5, null, null, true, null, false)); }
        @Override public boolean hasCookies(boolean privateBrowsing) { return hasCookies(); }
        @Override public void removeExpiredCookie() {}
        // WebView2 writes cookies itself; they are on disk once its browser
        // process exits (the engine waits for that when the app ends).
        @Override public void flush() {}
        @Override protected boolean allowFileSchemeCookiesImpl() { return file; }
        @Override protected void setAcceptFileSchemeCookiesImpl(boolean accept) { file = accept; }
    }
}
