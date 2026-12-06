// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.view.SurfaceControl;

/**
 * The AndroDos compositor (art/windows/java/framework_surface.cpp) as the
 * window manager sees it: reads back the frame a window's layer shows.
 */
final class HostCompositor {
    private HostCompositor() {}

    /**
     * Returns {width, height, frame number, distinct colors (capped at 4096),
     * frames committed, layer flags} of the layer's current buffer (zeros
     * without a buffer) and prints the frame to the diagnostics.
     */
    static native int[] capture(SurfaceControl layer);

    /** Gives a window layer its Win32 window (shown on its first frame). */
    static native boolean present(SurfaceControl layer, String title);

    /** Destroys the layer's Win32 window. */
    static native void dismiss(SurfaceControl layer);

    /**
     * Returns {client width, client height, window pixels equal to the layer's
     * frame, visible} as the window paints itself (PrintWindow).
     */
    static native int[] readWindow(SurfaceControl layer);

    /** The number of live Win32 windows. */
    static native int windows();
}
