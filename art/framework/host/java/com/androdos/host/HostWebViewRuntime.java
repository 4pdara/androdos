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

    /**
     * Back or Forward made over a page, whose window is WebView2's and not the
     * app's. window: the app's window (HWND) with the page. what (the bridge's
     * ADW_EVENT_NAVIGATE): 1 Back, 2 Forward, 3 a swipe with the fingers to the
     * right, 4 one to the left. Main thread. Returns true for a Forward that
     * the app did not take: the page may go forward itself.
     */
    public static boolean navigate(android.view.View page, long window, int what) {
        if (what < 1 || what > 4 || window == 0) {
            return false;
        }
        boolean forward = what == 2 || what == (HostLocaleManager.backToTheRight() ? 3 : 4);
        System.err.print("ANDRODOS_PAGE_NAVIGATION=" + (forward ? "forward" : "back") + " from="
                + (what == 3 ? "fingers-right" : what == 4 ? "fingers-left" : "key-or-button") + "\n");
        if (!forward) {
            HostCompositor.navigate(window, false);
            return false;
        }
        // The key goes through the app's views directly: the page's window has
        // the keyboard, and a window without the focus is sent only Back.
        long now = android.os.SystemClock.uptimeMillis();
        boolean handled = false;
        for (int action : new int[] {android.view.KeyEvent.ACTION_DOWN, android.view.KeyEvent.ACTION_UP}) {
            handled |= page.getRootView().dispatchKeyEvent(new android.view.KeyEvent(now, now, action,
                    android.view.KeyEvent.KEYCODE_FORWARD, 0, 0, android.view.KeyCharacterMap.VIRTUAL_KEYBOARD, 0,
                    android.view.KeyEvent.FLAG_FROM_SYSTEM));
        }
        return !handled;
    }
}
