// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

/**
 * The WebView2 runtime the engine admitted for this app process, for the
 * WebView provider ({@code com.androdos.webview.Engine}). The engine decides it
 * outside the AppContainer and passes it in the process's Windows environment
 * ({@code ANDRODOS_WEBVIEW_RUNTIME}), which the app's environment
 * ({@code System.getenv}) never shows: an app sees an Android app process's
 * environment (art/windows/java/guest_environment.hpp). The native is
 * registered by the engine (art/windows/java/framework_webview.cpp).
 */
public final class HostWebViewRuntime {
    private HostWebViewRuntime() {}

    /**
     * {@code "ok|<version>|"} or {@code "unavailable|<reason>|<version>"}; null for a
     * process the engine did not prepare for WebView. The runtime's folder, a
     * host path, stays with the engine, which starts WebView2 from it.
     */
    public static native String admitted();
}
