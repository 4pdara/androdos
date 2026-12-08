// SPDX-License-Identifier: Apache-2.0
package com.android.webview.chromium;

import android.webkit.WebViewDelegate;
import android.webkit.WebViewFactoryProvider;

/**
 * The factory class name the original {@code WebViewFactory} uses when the
 * framework's {@code use_b_entry_point} flag is on; the same provider.
 */
public final class WebViewChromiumFactoryProviderForB {
    private WebViewChromiumFactoryProviderForB() {}

    public static WebViewFactoryProvider create(WebViewDelegate delegate) {
        return com.androdos.webview.Provider.create(delegate, WebViewChromiumFactoryProviderForB.class.getName());
    }
}
