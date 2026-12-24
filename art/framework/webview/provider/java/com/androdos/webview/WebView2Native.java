// SPDX-License-Identifier: Apache-2.0
package com.androdos.webview;

import android.view.SurfaceControl;

/**
 * The provider's natives. They are registered by the engine (JNI on Windows
 * ART uses the System V convention: art/windows/java/framework_webview.cpp,
 * MAKE_JNI_* macros) when the original WebViewLibraryLoader loads this
 * provider's library (AndroDosWebView2.dll); the constants are those of
 * art/framework/webview/bridge/androdos_webview2_abi.h.
 */
public final class WebView2Native {
    private WebView2Native() {}

    static final int OP_CREATE = 2, OP_BOUNDS = 3, OP_NAVIGATE = 4, OP_NAVIGATE_STRING = 5, OP_SCRIPT = 6,
            OP_DOCUMENT_SCRIPT = 7, OP_SETTINGS = 8, OP_HISTORY = 9, OP_RESPOND = 10, OP_CLIENT = 11, OP_COOKIE = 12,
            OP_INPUT = 13, OP_CLOSE = 14, OP_BACKGROUND = 16, OP_FOCUS = 18, OP_DIALOG = 19,
            OP_CERTIFICATE = 20;
    static final int EVENT_READY = 1, EVENT_CREATED = 2, EVENT_NAVIGATION_ASK = 3, EVENT_NAVIGATION_STARTING = 4,
            EVENT_PAGE_STARTED = 5, EVENT_PAGE_FINISHED = 6, EVENT_TITLE = 7, EVENT_HISTORY = 8, EVENT_REQUEST = 9,
            EVENT_SCRIPT_RESULT = 10, EVENT_CONSOLE = 11, EVENT_PROCESS_FAILED = 12, EVENT_COOKIE = 13,
            EVENT_TEST = 15, EVENT_SOURCE = 16, EVENT_LOADING = 17, EVENT_DOWNLOAD = 18, EVENT_DIALOG = 19,
            EVENT_NAVIGATE = 20, EVENT_SCROLL = 21, EVENT_CERTIFICATE = 22;

    /** 0: the WebView2 environment is being created; negative: unavailable (see framework_webview.cpp). */
    static native int nativeStart(String runtimeFolder, String userDataFolder, String packageAndLanguage);

    static native void nativeCommand(int view, int kind, long id, String s1, String s2, String s3, int[] ints,
            byte[] bytes, long window);

    /** {HWND, x, y} of the Win32 window presenting a view root's layer, or null. */
    static native long[] nativeWindow(SurfaceControl surfaceControl);

    /** Called by the engine on its window thread (attached for the call): never blocks. */
    static void onEvent(int view, int kind, long id, String s1, String s2, String s3, int[] ints, byte[] bytes) {
        Engine.event(view, kind, id, s1, s2, s3, ints, bytes);
    }

    static void command(int view, int kind, long id, String s1, String s2, String s3, int[] ints, byte[] bytes, long window) {
        try {
            nativeCommand(view, kind, id, s1, s2, s3, ints, bytes, window);
        } catch (UnsatisfiedLinkError e) {
            Engine.unavailable("library-not-loaded", null);
        }
    }
}
