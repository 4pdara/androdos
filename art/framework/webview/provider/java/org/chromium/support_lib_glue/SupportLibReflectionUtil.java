// SPDX-License-Identifier: Apache-2.0
package org.chromium.support_lib_glue;

import java.lang.reflect.InvocationHandler;

/**
 * The class androidx.webkit looks up in the WebView provider's class loader,
 * with the factory method it calls (as in Chromium's WebView APK): the
 * provider's boundary implementation is com.androdos.webview.SupportLib.
 */
public final class SupportLibReflectionUtil {
    private SupportLibReflectionUtil() {
    }

    public static InvocationHandler createWebViewProviderFactory() {
        return com.androdos.webview.SupportLib.factory();
    }
}
