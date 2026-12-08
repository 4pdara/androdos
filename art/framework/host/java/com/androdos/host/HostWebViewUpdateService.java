// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.PackageInfo;
import android.os.Binder;
import android.os.IBinder;
import android.webkit.IWebViewUpdateService;
import android.webkit.WebViewProviderInfo;
import android.webkit.WebViewProviderResponse;

/**
 * Host side of {@code IWebViewUpdateService} ({@code webviewupdate}), the
 * system service the original {@code WebViewFactory} asks which WebView
 * provider package is current (art/framework/WEBVIEW-HOST.md, milestone 1).
 * There is one provider, {@link HostWebViewProvider}; it is ready as soon as
 * it is staged (no RELRO files to prepare), so {@code waitForAndGetProvider}
 * answers at once with {@code LIBLOAD_SUCCESS}, or with
 * {@code LIBLOAD_FAILED_LISTING_WEBVIEW_PACKAGES} when the runtime carries no
 * provider. Every call is recorded.
 */
final class HostWebViewUpdateService extends IWebViewUpdateService.Default {
    static final String SERVICE = "webviewupdate";
    static final String DESCRIPTOR = "android.webkit.IWebViewUpdateService";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final HostWebViewProvider provider;

    HostWebViewUpdateService(HostWebViewProvider provider) {
        this.provider = provider;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public WebViewProviderResponse waitForAndGetProvider() {
        if (provider == null) {
            HostLog.record("webviewupdate.waitForAndGetProvider -> no provider");
            return new WebViewProviderResponse(null, WebViewProviderResponse.STATUS_FAILED_LISTING_WEBVIEW_PACKAGES);
        }
        PackageInfo current = provider.current();
        HostLog.record("webviewupdate.waitForAndGetProvider -> " + current.packageName + " status=success");
        return new WebViewProviderResponse(current, WebViewProviderResponse.STATUS_SUCCESS);
    }

    @Override
    public PackageInfo getCurrentWebViewPackage() {
        HostLog.record("webviewupdate.getCurrentWebViewPackage");
        return provider == null ? null : provider.current();
    }

    @Override
    public String getCurrentWebViewPackageName() {
        HostLog.record("webviewupdate.getCurrentWebViewPackageName");
        return provider == null ? null : HostWebViewProvider.PACKAGE;
    }

    private WebViewProviderInfo[] packages() {
        return provider == null ? new WebViewProviderInfo[0] : new WebViewProviderInfo[] {
            new WebViewProviderInfo(HostWebViewProvider.PACKAGE, "AndroDos WebView (Microsoft Edge WebView2)", true, false, null)};
    }

    @Override
    public WebViewProviderInfo[] getAllWebViewPackages() {
        HostLog.record("webviewupdate.getAllWebViewPackages");
        return packages();
    }

    @Override
    public WebViewProviderInfo[] getValidWebViewPackages() {
        HostLog.record("webviewupdate.getValidWebViewPackages");
        return packages();
    }

    @Override
    public WebViewProviderInfo getDefaultWebViewPackage() {
        WebViewProviderInfo[] all = packages();
        return all.length > 0 ? all[0] : null;
    }

    @Override
    public void notifyRelroCreationCompleted() {
        HostLog.record("webviewupdate.notifyRelroCreationCompleted");
    }

    @Override
    public String changeProviderAndSetting(String newProvider) {
        HostLog.record("webviewupdate.changeProviderAndSetting " + newProvider + " refused");
        return provider == null ? null : HostWebViewProvider.PACKAGE;
    }
}
