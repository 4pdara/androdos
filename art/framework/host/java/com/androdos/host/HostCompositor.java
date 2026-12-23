// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.view.InputChannel;
import android.view.SurfaceControl;

/**
 * The AndroDos compositor (art/windows/java/framework_surface.cpp) as the
 * window manager sees it: reads back the frame a window's layer shows.
 */
final class HostCompositor {
    private HostCompositor() {}

    /**
     * Returns {width, height, frame number, distinct colors (capped at 4096),
     * frames committed, layer flags, pixel hash} of the layer's current buffer
     * (zeros without a buffer) and prints the frame to the diagnostics.
     */
    static native int[] capture(SurfaceControl layer);

    /**
     * Gives a window layer its Win32 window, shown while the layer is shown and
     * has a frame; input in it goes to {@code server}, the server end of the
     * window's input channel. The window belongs to the app's taskbar button
     * (AppUserModelID "AndroDos.App." and run-app's app id, else
     * {@code packageName}).
     */
    static native boolean present(SurfaceControl layer, String title, String packageName, InputChannel server);

    /**
     * Sets the layer's Win32 window title and icons: {@code big} and
     * {@code small} are ARGB rows of {@code bigSize} and {@code smallSize}
     * pixels (null keeps an icon).
     */
    static native boolean setIdentity(SurfaceControl layer, String title, int[] big, int bigSize, int[] small, int smallSize);

    /** {big, small}: the icon sizes in pixels for the DPI of the layer's window. */
    static native int[] iconSizes(SurfaceControl layer);

    /**
     * Composites a child window (dialog, popup) into {@code owner}'s window:
     * its frame x,y,width,height in the owner's client area, its surface
     * starting insetLeft,insetTop before the frame (surfaceInsets, shadows);
     * {@code flags} and {@code dim} are its WindowManager.LayoutParams flags
     * and dim amount (dim behind, touch modal). Touches are in frame coordinates.
     */
    static native boolean presentChild(SurfaceControl layer, InputChannel server, SurfaceControl owner, int x, int y,
            int width, int height, int insetLeft, int insetTop, int flags, float dim);

    /** Moves or resizes a child window's frame (same arguments as presentChild). */
    static native boolean place(SurfaceControl layer, int x, int y, int width, int height, int insetLeft, int insetTop);

    /** Posts a left-button press and release at a client point to the layer's window. */
    static native boolean click(SurfaceControl layer, int x, int y);

    /** Posts text to the layer's window as keyboard WM_CHAR messages. */
    static native boolean type(SurfaceControl layer, String text);

    /** Posts a key press and release (a Windows virtual-key code) to the layer's window. */
    static native boolean key(SurfaceControl layer, int virtualKey);

    /** Presses Back or Forward in the window (an HWND from HostWindowSession.desktopSwipe). */
    static native boolean navigate(long window, boolean forward);

    /**
     * Minimises the app's desktop windows, or shows them again, through
     * {@code layer}'s (null when there is none); the next window follows. The
     * window thread says when it is so (HostWindowSession.desktopAway).
     */
    static native void minimize(SurfaceControl layer, boolean away);

    /** Posts a mouse move without buttons to a client point of the layer's window. */
    static native boolean hover(SurfaceControl layer, int x, int y);

    /** Posts a wheel turn (1/120 detents, negative towards the user) at a client point. */
    static native boolean wheel(SurfaceControl layer, int x, int y, int delta);

    /** Sizes the layer's window client area from the desktop. */
    static native boolean resize(SurfaceControl layer, int width, int height);

    /**
     * The wallpaper image ({@link HostWallpaperManager}): {@code width*height}
     * ARGB pixels, row by row, shown opaque below every window that shows it.
     */
    static native void setWallpaper(int[] pixels, int width, int height);

    /**
     * Whether a window layer shows the wallpaper below it (its attributes'
     * FLAG_SHOW_WALLPAPER): the compositor draws the wallpaper scaled to
     * cover the window, centred, then the window's pixels over it.
     */
    static native boolean showWallpaper(SurfaceControl layer, boolean show);

    /** {width, height} of the layer's current buffer. */
    static native int[] frameSize(SurfaceControl layer);

    /** Posts the desktop's close request (WM_CLOSE) to the layer's window. */
    static native boolean close(SurfaceControl layer);

    /**
     * The app went to the background: its windows leave the screen and the taskbar at once, and none is
     * shown ({@code true}); or it comes back: they do, not minimised, and in front ({@link HostBackground}).
     */
    static native void background(boolean on);

    /** Gives ({@code true}) or takes the window's input focus (a FocusEvent). */
    static native boolean focus(SurfaceControl layer, boolean focused);

    /** The number of buffers committed to the layer. */
    static native long frames(SurfaceControl layer);

    /** {sent, finished, handled} input events on the layer's window channel. */
    static native long[] inputCounts(SurfaceControl layer);

    /** Destroys the layer's Win32 window. */
    static native void dismiss(SurfaceControl layer);

    /**
     * Returns {client width, client height, window pixels equal to the layer's
     * frame, visible} as the window paints itself (PrintWindow).
     */
    static native int[] readWindow(SurfaceControl layer);

    /**
     * Has the layer's window handle its pending frame now (it is shown with its
     * first one); returns whether it is visible. Reads no pixels.
     */
    static native boolean showFrame(SurfaceControl layer);

    /** The number of live Win32 windows. */
    static native int windows();

    /**
     * True when HWUI's GPU renderer is installed (A5 milestone 2, ANDRODOS_GPU:
     * the original HardwareRenderer natives over ANGLE); windows are then drawn
     * by ThreadedRenderer on HWUI's RenderThread.
     */
    static native boolean hardwareRenderer();
}
