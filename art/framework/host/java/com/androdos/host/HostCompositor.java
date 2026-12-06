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
}
