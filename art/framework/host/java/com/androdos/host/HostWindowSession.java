// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.res.Configuration;
import android.graphics.Rect;
import android.os.Binder;
import android.os.IBinder;
import android.view.IWindow;
import android.view.IWindowSession;
import android.view.InputChannel;
import android.view.InsetsSourceControl;
import android.view.InsetsState;
import android.view.SurfaceControl;
import android.view.View;
import android.view.WindowManager;
import android.view.WindowManagerGlobal;
import android.view.WindowRelayoutResult;

import java.util.HashMap;
import java.util.Map;

/**
 * A window session (A1 step 5, A2; art/framework/WINDOW-HOST.md).
 * Adding a window opens an input channel pair: the session keeps the server
 * end (Windows input goes through it) and gives the app the client end. With
 * windows presented, a visible window gets a BLAST layer and a Win32 window;
 * the layer is shown once the window has drawn. Other calls keep the AIDL
 * default results and are visible in HostLog when recorded.
 */
final class HostWindowSession extends IWindowSession.Default {
    static final String DESCRIPTOR = "android.view.IWindowSession";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final Map<IBinder, InputChannel> inputChannels = new HashMap<>();
    private final Map<IBinder, SurfaceControl> layers = new HashMap<>();
    // Each window's IWindow and size (the Win32 client area), by window token.
    private final Map<IBinder, IWindow> windows = new HashMap<>();
    private final Map<IBinder, Rect> sizes = new HashMap<>();
    private final java.util.List<SurfaceControl> hidden = new java.util.ArrayList<>();
    private static HostWindowSession current;

    HostWindowSession() {
        binder.attachInterface(this, DESCRIPTOR);
        synchronized (HostWindowSession.class) {
            current = this;
        }
    }

    private Rect bounds(IBinder key) {
        synchronized (layers) {
            Rect size = sizes.get(key);
            return size != null ? new Rect(size) : new Rect(0, 0, HostDisplayManager.WIDTH, HostDisplayManager.HEIGHT);
        }
    }

    /**
     * The desktop resized a window's Win32 client area (the engine's window
     * thread calls this): as the window manager does, the window gets its new
     * frames and configuration through IWindow.resized and relayouts at the
     * new size on its own thread.
     */
    static void desktopResized(final int layerId, final int width, final int height) {
        final HostWindowSession session;
        synchronized (HostWindowSession.class) {
            session = current;
        }
        if (session == null || width <= 0 || height <= 0) {
            return;
        }
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                session.resize(layerId, width, height);
            }
        });
    }

    private void resize(int layerId, int width, int height) {
        IWindow window = null;
        synchronized (layers) {
            for (Map.Entry<IBinder, SurfaceControl> entry : layers.entrySet()) {
                if (entry.getValue().getLayerId() == layerId) {
                    window = windows.get(entry.getKey());
                    Rect size = sizes.get(entry.getKey());
                    if (size != null && size.width() == width && size.height() == height) {
                        return;
                    }
                    sizes.put(entry.getKey(), new Rect(0, 0, width, height));
                }
            }
        }
        if (window == null) {
            return;
        }
        HostLog.record("session.resized " + width + "x" + height);
        Rect bounds = new Rect(0, 0, width, height);
        android.window.ClientWindowFrames frames = new android.window.ClientWindowFrames();
        frames.frame.set(bounds);
        frames.displayFrame.set(bounds);
        frames.parentFrame.set(bounds);
        frames.compatScale = 1f;
        android.util.MergedConfiguration merged = new android.util.MergedConfiguration(
                HostActivityLauncher.windowConfiguration(width, height), new Configuration());
        InsetsState insets = new InsetsState();
        insets.setDisplayFrame(bounds);
        try {
            window.resized(frames, false, merged, insets, true, false, android.view.Display.DEFAULT_DISPLAY, 0, false, null);
        } catch (android.os.RemoteException e) {
            HostLog.record("session.resized failed " + e);
        }
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public int addToDisplayAsUser(IWindow window, WindowManager.LayoutParams attrs, int viewVisibility,
            int displayId, int userId, int requestedVisibleTypes, InputChannel outInputChannel,
            InsetsState outInsetsState, InsetsSourceControl.Array outActiveControls, Rect outAttachedFrame,
            float[] outSizeCompatScale) {
        HostLog.record("session.addToDisplayAsUser " + (attrs == null ? null : attrs.getTitle()) + " display=" + displayId);
        if (displayId != android.view.Display.DEFAULT_DISPLAY) {
            return WindowManagerGlobal.ADD_INVALID_DISPLAY;
        }
        IBinder key = window.asBinder();
        synchronized (layers) {
            windows.put(key, window);
        }
        synchronized (inputChannels) {
            if (inputChannels.containsKey(key)) {
                return WindowManagerGlobal.ADD_DUPLICATE_ADD;
            }
            if (outInputChannel != null) {
                InputChannel[] pair = InputChannel.openInputChannelPair(String.valueOf(attrs.getTitle()));
                pair[1].copyTo(outInputChannel);
                pair[1].dispose();
                inputChannels.put(key, pair[0]);
            } else {
                inputChannels.put(key, null);
            }
        }
        if (outAttachedFrame != null) {
            outAttachedFrame.setEmpty();
        }
        if (outSizeCompatScale != null && outSizeCompatScale.length > 0) {
            outSizeCompatScale[0] = 1f;
        }
        // The window manager tells the app whether its token is visible; without
        // ADD_FLAG_APP_VISIBLE the original ViewRootImpl lays the window out as GONE.
        // A1 (no presentation) keeps the window hidden.
        return HostActivityLauncher.presentWindows()
                ? WindowManagerGlobal.ADD_OKAY | WindowManagerGlobal.ADD_FLAG_APP_VISIBLE
                : WindowManagerGlobal.ADD_OKAY;
    }

    /**
     * Lays the window out over the whole AndroDos display (A2: one desktop window
     * per Android window) and, while it is visible, gives the app a SurfaceControl
     * for the window's BLAST layer, as the window manager does on a device.
     */
    @Override
    public int relayout(IWindow window, WindowManager.LayoutParams attrs, int requestedWidth, int requestedHeight,
            int viewVisibility, int flags, int seq, int lastSyncSeqId, WindowRelayoutResult outRelayoutResult) {
        HostLog.record("session.relayout visibility=" + viewVisibility);
        IBinder key = window.asBinder();
        Rect bounds = bounds(key);
        outRelayoutResult.frames.frame.set(bounds);
        outRelayoutResult.frames.displayFrame.set(bounds);
        outRelayoutResult.frames.parentFrame.set(bounds);
        outRelayoutResult.frames.compatScale = 1f;
        Configuration config = HostActivityLauncher.windowConfiguration(bounds.width(), bounds.height());
        outRelayoutResult.mergedConfiguration.setConfiguration(config, new Configuration());
        outRelayoutResult.insetsState.setDisplayFrame(bounds);
        outRelayoutResult.syncSeqId = lastSyncSeqId;
        int result = 0;
        synchronized (layers) {
            SurfaceControl layer = layers.get(key);
            if (viewVisibility == View.VISIBLE && HostActivityLauncher.presentWindows()) {
                if (layer == null) {
                    String title = attrs != null ? String.valueOf(attrs.getTitle()) : "window";
                    layer = new SurfaceControl.Builder().setName(title).setBLASTLayer()
                            .setBufferSize(bounds.width(), bounds.height())
                            .setFormat(attrs != null ? attrs.format : android.graphics.PixelFormat.OPAQUE)
                            .build();
                    layers.put(key, layer);
                    InputChannel server;
                    synchronized (inputChannels) {
                        server = inputChannels.get(key);
                    }
                    if (!HostCompositor.present(layer, title, server)) {
                        HostLog.record("compositor.present failed " + title);
                    }
                    result |= WindowManagerGlobal.RELAYOUT_RES_FIRST_TIME | WindowManagerGlobal.RELAYOUT_RES_SURFACE_CHANGED;
                }
                outRelayoutResult.surfaceControl.copyFrom(layer, "HostWindowSession.relayout");
            } else {
                outRelayoutResult.surfaceControl.release();
                if (layer != null && viewVisibility != View.VISIBLE && HostActivityLauncher.interactive()) {
                    // Product run: a window the app hides (its activity
                    // stopped behind another) leaves the desktop; showing it
                    // again presents a new layer and Win32 window.
                    layers.remove(key);
                    hidden.add(layer);
                }
            }
        }
        for (SurfaceControl gone : drainHidden()) {
            HostCompositor.dismiss(gone);
            gone.release();
        }
        return result;
    }

    /** The app drew a frame into its layer; the first one completes the window's first draw. */
    @Override
    public void finishDrawing(IWindow window, SurfaceControl.Transaction postDrawTransaction, int seqId) {
        HostLog.record("session.finishDrawing seq=" + seqId);
        SurfaceControl layer;
        synchronized (layers) {
            layer = layers.get(window.asBinder());
        }
        // As the window manager does once a window has drawn: apply the app's
        // post-draw transaction together with showing the window's layer.
        SurfaceControl.Transaction show = new SurfaceControl.Transaction();
        if (postDrawTransaction != null) {
            show.merge(postDrawTransaction);
        }
        if (layer != null) {
            show.show(layer);
        }
        show.apply();
        int[] frame = layer != null ? HostCompositor.capture(layer) : null;
        int[] shown = layer != null ? HostCompositor.readWindow(layer) : null;
        if (frame != null) {
            HostLog.record("compositor.frame " + frame[0] + "x" + frame[1] + " #" + frame[2] + " colors=" + frame[3]
                    + " commits=" + frame[4] + " flags=" + frame[5]);
        }
        if (shown != null) {
            HostLog.record("compositor.window " + shown[0] + "x" + shown[1] + " equal=" + shown[2] + " visible=" + shown[3]);
        }
        // The shown window is the top window: the window manager focuses it.
        if (layer != null && !HostCompositor.focus(layer, true)) {
            HostLog.record("compositor.focus failed");
        }
        HostActivityLauncher.windowDrawn(frame, shown, layer);
    }

    @Override
    public void remove(IBinder clientToken) {
        HostLog.record("session.remove");
        InputChannel server;
        synchronized (inputChannels) {
            server = inputChannels.remove(clientToken);
        }
        if (server != null) {
            server.dispose();
        }
        SurfaceControl layer;
        synchronized (layers) {
            layer = layers.remove(clientToken);
            windows.remove(clientToken);
            sizes.remove(clientToken);
        }
        if (layer != null) {
            HostCompositor.dismiss(layer);
            layer.release();
        }
    }

    private java.util.List<SurfaceControl> drainHidden() {
        synchronized (layers) {
            java.util.List<SurfaceControl> result = new java.util.ArrayList<>(hidden);
            hidden.clear();
            return result;
        }
    }
}
