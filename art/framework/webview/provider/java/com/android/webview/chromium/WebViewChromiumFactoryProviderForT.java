// SPDX-License-Identifier: Apache-2.0
package com.android.webview.chromium;

import android.webkit.WebViewDelegate;
import android.webkit.WebViewFactoryProvider;

/**
 * The class the original {@code android.webkit.WebViewFactory} loads from the
 * current WebView provider package and calls {@code create(WebViewDelegate)}
 * on ({@code WebViewFactoryProvider.getWebViewFactoryClassName()}: this name
 * while the framework's {@code use_b_entry_point} flag is off, as in the
 * pinned Android 16 Framework). Only the name is Chromium's; the provider is
 * AndroDos's own over Microsoft Edge WebView2 (art/framework/WEBVIEW-HOST.md).
 */
public final class WebViewChromiumFactoryProviderForT {
    private WebViewChromiumFactoryProviderForT() {}

    public static WebViewFactoryProvider create(WebViewDelegate delegate) {
        return com.androdos.webview.Provider.create(delegate, WebViewChromiumFactoryProviderForT.class.getName());
    }
}
