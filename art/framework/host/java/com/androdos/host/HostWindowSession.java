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
    // Each window's layout parameters and the frame it was last laid out at.
    private final Map<IBinder, WindowManager.LayoutParams> params = new HashMap<>();
    private final Map<IBinder, Rect> frames = new HashMap<>();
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
                    if (parentOf(entry.getKey()) != null) {
                        return;  // a child window follows its own layout, not the desktop
                    }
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

    /**
     * How the window asked to be drawn, from the original framework's own
     * answers (docs/APP-COMPATIBILITY.md, owner decision 15 December 2026): its
     * attributes' FLAG_HARDWARE_ACCELERATED (set by Activity.attach from the
     * ActivityInfo the original PackageParser resolved, or by the app) and,
     * for an activity's window, that ActivityInfo's FLAG_HARDWARE_ACCELERATED.
     * One line per window (the layer is named by its title); the GPU pass
     * exempts a window's software frames only when it asked for software.
     */
    private static void reportRendering(WindowManager.LayoutParams attrs) {
        if (attrs == null) {
            return;
        }
        boolean windowHardware = (attrs.flags & WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED) != 0;
        String component = "-";
        String activityHardware = "-";
        try {
            // The window's activity and its ActivityInfo as the original
            // PackageParser resolved it (no host call is recorded).
            android.app.Activity activity = attrs.token != null
                    ? android.app.ActivityThread.currentActivityThread().getActivity(attrs.token) : null;
            if (activity != null) {
                android.content.ComponentName name = activity.getComponentName();
                component = name.flattenToString();
                HostPackageManager packages = HostActivityLauncher.packages();
                android.content.pm.ActivityInfo info = packages != null ? packages.activityInfoQuietly(name) : null;
                if (info != null) {
                    activityHardware = (info.flags & android.content.pm.ActivityInfo.FLAG_HARDWARE_ACCELERATED) != 0 ? "1" : "0";
                }
            }
        } catch (Throwable e) {
            activityHardware = "error";
        }
        String reason = windowHardware ? "-" : "0".equals(activityHardware) ? "activity-info" : "window-attributes";
        System.err.println("ANDRODOS_WINDOW_RENDERING layer=" + encode(String.valueOf(attrs.getTitle()))
                + " type=" + attrs.type + " component=" + encode(component)
                + " hardware_accelerated=" + (windowHardware ? 1 : 0)
                + " activity_hardware_accelerated=" + activityHardware + " software_requested_by=" + reason);
    }

    private static String encode(String value) {
        try {
            return java.net.URLEncoder.encode(value, "UTF-8");
        } catch (java.io.UnsupportedEncodingException e) {
            throw new AssertionError(e);
        }
    }

    @Override
    public int addToDisplayAsUser(IWindow window, WindowManager.LayoutParams attrs, int viewVisibility,
            int displayId, int userId, int requestedVisibleTypes, InputChannel outInputChannel,
            InsetsState outInsetsState, InsetsSourceControl.Array outActiveControls, Rect outAttachedFrame,
            float[] outSizeCompatScale) {
        HostLog.record("session.addToDisplayAsUser " + (attrs == null ? null : attrs.getTitle()) + " display=" + displayId);
        reportRendering(attrs);
        if (displayId != android.view.Display.DEFAULT_DISPLAY) {
            return WindowManagerGlobal.ADD_INVALID_DISPLAY;
        }
        IBinder key = window.asBinder();
        synchronized (layers) {
            windows.put(key, window);
            WindowManager.LayoutParams copy = new WindowManager.LayoutParams();
            if (attrs != null) {
                copy.copyFrom(attrs);
            }
            params.put(key, copy);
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
        // The window starts in the display's touch mode (ADD_FLAG_IN_TOUCH_MODE).
        final int touch = HostWindowManager.inTouchMode() ? WindowManagerGlobal.ADD_FLAG_IN_TOUCH_MODE : 0;
        return HostActivityLauncher.presentWindows()
                ? WindowManagerGlobal.ADD_OKAY | WindowManagerGlobal.ADD_FLAG_APP_VISIBLE | touch
                : WindowManagerGlobal.ADD_OKAY | touch;
    }

    /**
     * Lays the window out over the whole AndroDos display (A2: one desktop window
     * per Android window) and, while it is visible, gives the app a SurfaceControl
     * for the window's BLAST layer, as the window manager does on a device.
     */
    /**
     * The window an activity's dialog (same token, an application window
     * type) or a sub-window (its token is the parent window) belongs to, if
     * that window is shown; null for a top-level window. Under the layers lock.
     */
    private IBinder parentOf(IBinder key) {
        WindowManager.LayoutParams p = params.get(key);
        if (p == null || p.token == null || p.type == WindowManager.LayoutParams.TYPE_BASE_APPLICATION) {
            return null;
        }
        if (p.type >= WindowManager.LayoutParams.FIRST_SUB_WINDOW && p.type <= WindowManager.LayoutParams.LAST_SUB_WINDOW) {
            return p.token != key && layers.containsKey(p.token) ? p.token : null;
        }
        for (Map.Entry<IBinder, WindowManager.LayoutParams> e : params.entrySet()) {
            if (e.getKey() != key && e.getValue().type == WindowManager.LayoutParams.TYPE_BASE_APPLICATION
                    && e.getValue().token == p.token && layers.containsKey(e.getKey())) {
                return e.getKey();
            }
        }
        return null;
    }

    /**
     * Lays the window out as the window manager does: a top-level window
     * (an activity's) fills its desktop window; a child window (dialog,
     * popup) gets its requested size placed by its gravity and offsets in
     * its parent window (Gravity.apply, centered without gravity), and is
     * composited into the parent's desktop window at that frame, as
     * SurfaceFlinger composites it (alpha, dim behind, modal touches).
     * While visible the window gets a SurfaceControl for its BLAST layer.
     */
    @Override
    public int relayout(IWindow window, WindowManager.LayoutParams attrs, int requestedWidth, int requestedHeight,
            int viewVisibility, int flags, int seq, int lastSyncSeqId, WindowRelayoutResult outRelayoutResult) {
        HostLog.record("session.relayout visibility=" + viewVisibility + " requested=" + requestedWidth + "x" + requestedHeight);
        IBinder key = window.asBinder();
        IBinder parent;
        WindowManager.LayoutParams p;
        synchronized (layers) {
            p = params.get(key);
            if (p == null) {
                p = new WindowManager.LayoutParams();
                params.put(key, p);
            }
            if (attrs != null) {
                p.copyFrom(attrs);
            }
            parent = parentOf(key);
        }
        Rect container = bounds(parent != null ? parent : key);
        Rect frame;
        if (parent == null) {
            frame = new Rect(container);
        } else {
            int pw = container.width();
            int ph = container.height();
            int w = p.width == WindowManager.LayoutParams.MATCH_PARENT ? pw
                    : requestedWidth > 0 ? requestedWidth : p.width > 0 ? p.width : pw;
            int h = p.height == WindowManager.LayoutParams.MATCH_PARENT ? ph
                    : requestedHeight > 0 ? requestedHeight : p.height > 0 ? p.height : ph;
            w = Math.max(1, Math.min(w, pw));
            h = Math.max(1, Math.min(h, ph));
            frame = new Rect();
            android.view.Gravity.apply(p.gravity, w, h, container, p.x, p.y, frame);
            frame.offsetTo(Math.max(0, Math.min(frame.left, pw - w)), Math.max(0, Math.min(frame.top, ph - h)));
        }
        outRelayoutResult.frames.frame.set(frame);
        outRelayoutResult.frames.displayFrame.set(container);
        outRelayoutResult.frames.parentFrame.set(container);
        outRelayoutResult.frames.compatScale = 1f;
        Configuration config = HostActivityLauncher.windowConfiguration(container.width(), container.height());
        outRelayoutResult.mergedConfiguration.setConfiguration(config, new Configuration());
        outRelayoutResult.insetsState.setDisplayFrame(container);
        outRelayoutResult.syncSeqId = lastSyncSeqId;
        int result = 0;
        synchronized (layers) {
            SurfaceControl layer = layers.get(key);
            SurfaceControl parentLayer = parent != null ? layers.get(parent) : null;
            if (viewVisibility == View.VISIBLE && HostActivityLauncher.presentWindows()) {
                if (layer == null) {
                    String title = attrs != null ? String.valueOf(attrs.getTitle()) : "window";
                    layer = new SurfaceControl.Builder().setName(title).setBLASTLayer()
                            .setBufferSize(frame.width(), frame.height())
                            .setFormat(attrs != null ? attrs.format : android.graphics.PixelFormat.OPAQUE)
                            .build();
                    layers.put(key, layer);
                    InputChannel server;
                    synchronized (inputChannels) {
                        server = inputChannels.get(key);
                    }
                    boolean presented = parentLayer != null
                            ? HostCompositor.presentChild(layer, server, parentLayer, frame.left, frame.top, frame.width(),
                                    frame.height(), p.surfaceInsets.left, p.surfaceInsets.top, p.flags, p.dimAmount)
                            : HostCompositor.present(layer, title, server);
                    if (!presented) {
                        HostLog.record("compositor.present failed " + title);
                    }
                    result |= WindowManagerGlobal.RELAYOUT_RES_FIRST_TIME | WindowManagerGlobal.RELAYOUT_RES_SURFACE_CHANGED;
                } else {
                    Rect last = frames.get(key);
                    // ViewRootImpl sizes the BLAST buffers to the frame itself;
                    // a child composited into its parent follows its frame.
                    if (parentLayer != null && last != null && !last.equals(frame)) {
                        HostCompositor.place(layer, frame.left, frame.top, frame.width(), frame.height(),
                                p.surfaceInsets.left, p.surfaceInsets.top);
                    }
                }
                frames.put(key, new Rect(frame));
                if (parent == null) {
                    // The wallpaper below a window that shows it (a launcher's).
                    HostWallpaperManager.show(layer, p);
                }
                outRelayoutResult.surfaceControl.copyFrom(layer, "HostWindowSession.relayout");
            } else {
                outRelayoutResult.surfaceControl.release();
                if (layer != null && viewVisibility != View.VISIBLE && HostActivityLauncher.interactive()) {
                    // Product run: a window the app hides (its activity
                    // stopped behind another) leaves the desktop; showing it
                    // again presents a new layer and Win32 window.
                    layers.remove(key);
                    frames.remove(key);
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
            params.remove(clientToken);
            frames.remove(clientToken);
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
