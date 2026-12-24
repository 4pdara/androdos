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
    // Activity windows shown for their dialog before their own first layout (presentUnder).
    private final java.util.Set<IBinder> early = new java.util.HashSet<>();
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
            return size != null ? new Rect(size) : new Rect(0, 0, HostDisplayManager.width(), HostDisplayManager.height());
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

    /**
     * A window moved to a monitor with another DPI (the engine's window
     * thread calls this before the window takes its new size): the display
     * density changes, as on a phone whose display density changes
     * (HostActivityLauncher.densityChanged), and the windows' icons are
     * drawn again for the new DPI.
     */
    static void desktopDpiChanged(final int layerId, final int windowsDpi) {
        final HostWindowSession session;
        synchronized (HostWindowSession.class) {
            session = current;
        }
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                HostActivityLauncher.densityChanged(windowsDpi);
                if (session != null) {
                    session.refreshIdentities();
                }
            }
        });
    }

    /**
     * The app's window was minimised, or is shown again (the engine's window
     * thread calls this): the task pauses and stops, or resumes
     * ({@link HostTask#inBack}).
     */
    static void desktopAway(final boolean away) {
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                HostTask.inBack(away);
            }
        });
    }

    /** Minimises the app's window, or shows it again; a window that is still to come follows. */
    static void minimize(boolean away) {
        final HostWindowSession session;
        synchronized (HostWindowSession.class) {
            session = current;
        }
        SurfaceControl layer = null;
        if (session != null) {
            synchronized (session.layers) {
                layer = session.drawnLayer();
            }
        }
        HostCompositor.minimize(layer, away);
    }

    // The layers with a desktop window of their own that have shown a frame.
    private final java.util.Set<SurfaceControl> drawn = new java.util.HashSet<>();

    private SurfaceControl drawnLayer() {
        drawn.retainAll(layers.values());
        return drawn.isEmpty() ? null : drawn.iterator().next();
    }

    /** Whether the app has a desktop window that is or was shown. */
    static boolean drawn() {
        final HostWindowSession session;
        synchronized (HostWindowSession.class) {
            session = current;
        }
        if (session == null) {
            return false;
        }
        synchronized (session.layers) {
            return session.drawnLayer() != null;
        }
    }

    /** An activity that stopped with its task is behind another one now: its desktop window goes, as when it stops there. */
    static void leave(IBinder activityToken) {
        final HostWindowSession session;
        synchronized (HostWindowSession.class) {
            session = current;
        }
        if (session == null) {
            return;
        }
        synchronized (session.layers) {
            IBinder key = session.baseWindow(activityToken, null);
            SurfaceControl layer = key == null ? null : session.layers.remove(key);
            if (layer == null) {
                return;
            }
            session.frames.remove(key);
            session.early.remove(key);
            session.hidden.add(layer);
        }
        for (SurfaceControl gone : session.drainHidden()) {
            HostCompositor.dismiss(gone);
            gone.release();
        }
    }

    // Main thread: whether what is under the pointer scrolls to its left and to
    // its right, asked when the swipe under way started.
    private static boolean scrollsLeft;
    private static boolean scrollsRight;

    /**
     * Two fingers move across the touchpad (the engine's window thread, at a
     * point of the window): Back or Forward, unless something under the
     * pointer can itself scroll that way. right: the content would scroll to
     * its right (the fingers move to the left); which of Back and Forward that
     * is depends on the interface's direction. What scrolls is asked when the
     * swipe starts: a list that reaches its end during the swipe took it.
     */
    static void desktopSwipe(final long window, final int x, final int y, final boolean right, final boolean forward,
            final boolean done) {
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                if (!done) {
                    scrollsLeft = under(x, y, -1);
                    scrollsRight = under(x, y, 1);
                    return;
                }
                boolean taken = right ? scrollsRight : scrollsLeft;
                System.err.print("ANDRODOS_SWIPE=" + (forward ? "forward" : "back") + " fingers=" + (right ? "left" : "right")
                        + " taken=" + (taken ? 1 : 0) + "\n");
                if (!taken) {
                    HostCompositor.navigate(window, forward);
                }
            }
        });
    }

    /**
     * Whether something at the point of the focused window scrolls sideways in
     * the direction. The pointer may be on a window that is not the desktop's
     * active one: then no window has the focus, and all of them are asked.
     */
    private static boolean under(int x, int y, int direction) {
        java.util.List<android.view.View> roots = WindowManagerGlobal.getInstance().getWindowViews();
        boolean focused = false;
        for (android.view.View root : roots) {
            focused |= root.hasWindowFocus();
        }
        for (android.view.View root : roots) {
            if ((!focused || root.hasWindowFocus()) && scrolls(root, x, y, direction)) {
                return true;
            }
        }
        return false;
    }

    /** Whether the view, or one of its views at the point, scrolls sideways in the direction. */
    private static boolean scrolls(android.view.View view, float x, float y, int direction) {
        if (view instanceof android.webkit.WebView) {
            // The page decides, from the same wheel (swipe_script.h).
            return true;
        }
        android.view.accessibility.AccessibilityNodeProvider nodes = null;
        if (view instanceof android.view.ViewGroup) {
            try {
                nodes = view.getAccessibilityNodeProvider();
            } catch (RuntimeException e) {
                HostLog.record("swipe.nodes " + e);
            }
        }
        if (nodes != null) {
            // Jetpack Compose draws a whole screen in one view, and that view
            // answers canScrollHorizontally for the last place that was
            // touched. Its accessibility nodes say what is at the point.
            int[] origin = new int[2];
            view.getLocationOnScreen(origin);
            try {
                if (nodeScrolls(nodes, android.view.accessibility.AccessibilityNodeProvider.HOST_VIEW_ID,
                        origin[0] + (int) x, origin[1] + (int) y, direction, 0)) {
                    return true;
                }
            } catch (RuntimeException e) {
                HostLog.record("swipe.nodes " + e);
            }
        } else if (view instanceof android.widget.TextView
                && ((android.widget.TextView) view).getMovementMethod() == null) {
            // A line of text reports the width of its layout as a range to
            // scroll, but only a movement method scrolls it.
            return false;
        } else if (view.canScrollHorizontally(direction)) {
            return true;
        }
        if (view instanceof android.view.ViewGroup) {
            android.view.ViewGroup group = (android.view.ViewGroup) view;
            for (int i = group.getChildCount() - 1; i >= 0; i--) {
                android.view.View child = group.getChildAt(i);
                float inX = x + group.getScrollX() - child.getX();
                float inY = y + group.getScrollY() - child.getY();
                if (child.getVisibility() == android.view.View.VISIBLE && inX >= 0 && inY >= 0
                        && inX < child.getWidth() && inY < child.getHeight() && scrolls(child, inX, inY, direction)) {
                    return true;
                }
            }
        }
        return false;
    }

    /** The same for the accessibility nodes a view draws its content as: those at the point of the screen. */
    private static boolean nodeScrolls(android.view.accessibility.AccessibilityNodeProvider nodes, int id, int x, int y,
            int direction, int depth) {
        android.view.accessibility.AccessibilityNodeInfo node = nodes.createAccessibilityNodeInfo(id);
        if (node == null || depth > 100) {
            return false;
        }
        android.graphics.Rect bounds = new android.graphics.Rect();
        node.getBoundsInScreen(bounds);
        if (depth > 0 && !bounds.contains(x, y)) {
            return false;
        }
        if (node.getActionList().contains(direction > 0
                ? android.view.accessibility.AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_RIGHT
                : android.view.accessibility.AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_LEFT)) {
            return true;
        }
        for (int i = 0; i < node.getChildCount(); i++) {
            long child = node.getChildId(i);
            int virtual = android.view.accessibility.AccessibilityNodeInfo.getVirtualDescendantId(child);
            // A real child view of the view (none of its own nodes) is asked with the views.
            if (virtual != android.view.accessibility.AccessibilityNodeProvider.HOST_VIEW_ID && virtual != id
                    && nodeScrolls(nodes, virtual, x, y, direction, depth + 1)) {
                return true;
            }
        }
        return false;
    }

    /**
     * The activity's task description changed (Activity.setTaskDescription):
     * a label it sets is the title of its window, as Recents shows it.
     */
    static void taskDescriptionChanged(IBinder activityToken, CharSequence label) {
        final HostWindowSession session;
        synchronized (HostWindowSession.class) {
            session = current;
        }
        if (session == null || activityToken == null) {
            return;
        }
        String text = label == null || label.length() == 0 ? null : label.toString();
        synchronized (TASK_LABELS) {
            String previous = text == null ? TASK_LABELS.remove(activityToken) : TASK_LABELS.put(activityToken, text);
            if (java.util.Objects.equals(previous, text)) {
                return;  // Activity.onApplyThemeResource sets a description without a label for every activity
            }
        }
        session.refreshIdentities();
    }

    private static final Map<IBinder, String> TASK_LABELS = new HashMap<>();

    /**
     * The window's title as Android shows the window's task (Recents): the
     * label of the activity's task description if it set one, else the
     * activity's label (android:label, or the application's), from its
     * ActivityInfo as the original PackageParser resolved it.
     */
    private static String windowLabel(WindowManager.LayoutParams attrs) {
        if (attrs != null && attrs.token != null) {
            synchronized (TASK_LABELS) {
                String label = TASK_LABELS.get(attrs.token);
                if (label != null) {
                    return label;
                }
            }
        }
        try {
            android.content.pm.ActivityInfo info = activityInfo(attrs);
            android.app.Application app = android.app.ActivityThread.currentApplication();
            if (info != null && app != null) {
                CharSequence label = info.loadLabel(app.getPackageManager());
                if (label != null && label.length() > 0) {
                    return label.toString();
                }
            }
            android.content.pm.ApplicationInfo application = HostActivityLauncher.applicationInfo();
            if (application != null && app != null) {
                CharSequence label = application.loadLabel(app.getPackageManager());
                if (label != null && label.length() > 0) {
                    return label.toString();
                }
            }
        } catch (Throwable e) {  // the label is cosmetic: never fails the window
            HostLog.record("session.label " + e);
        }
        return attrs != null ? String.valueOf(attrs.getTitle()) : "window";
    }

    /** The app's package name (read without the launcher's lock: relayout runs on the app's thread). */
    private static String packageName() {
        android.content.pm.ApplicationInfo app = HostActivityLauncher.applicationInfo();
        return app != null ? app.packageName : null;
    }

    /** The ActivityInfo of an activity's window, or null. */
    private static android.content.pm.ActivityInfo activityInfo(WindowManager.LayoutParams attrs) {
        if (attrs == null || attrs.token == null || attrs.type < WindowManager.LayoutParams.FIRST_APPLICATION_WINDOW
                || attrs.type > WindowManager.LayoutParams.LAST_APPLICATION_WINDOW) {
            return null;
        }
        android.app.Activity activity = android.app.ActivityThread.currentActivityThread().getActivity(attrs.token);
        HostPackageManager packages = HostActivityLauncher.packages();
        return activity != null && packages != null ? packages.activityInfoQuietly(activity.getComponentName()) : null;
    }

    /**
     * The window's launcher icon (the activity's android:icon, else the
     * application's, else the system's default app icon; adaptive icons
     * drawn with the system's icon mask) as {@code size} x {@code size}
     * ARGB pixels, or null. Without {@code attrs}: the application's.
     */
    static int[] iconPixels(WindowManager.LayoutParams attrs, int size) {
        if (size <= 0) {
            return null;
        }
        try {
            android.app.Application app = android.app.ActivityThread.currentApplication();
            if (app == null) {
                return null;
            }
            android.content.pm.PackageItemInfo item = activityInfo(attrs);
            if (item == null) {
                item = HostActivityLauncher.applicationInfo();
            }
            if (item == null) {
                return null;
            }
            android.graphics.drawable.Drawable icon = item.loadUnbadgedIcon(app.getPackageManager());
            if (icon == null) {
                return null;
            }
            android.graphics.Bitmap bitmap = android.graphics.Bitmap.createBitmap(size, size, android.graphics.Bitmap.Config.ARGB_8888);
            android.graphics.Canvas canvas = new android.graphics.Canvas(bitmap);
            icon.setBounds(0, 0, size, size);
            icon.draw(canvas);
            canvas.setBitmap(null);
            int[] pixels = new int[size * size];
            bitmap.getPixels(pixels, 0, size, 0, 0, size, size);
            bitmap.recycle();
            return pixels;
        } catch (Throwable e) {  // the icon is cosmetic: never fails the window
            System.err.print("ANDRODOS_WINDOW_ICON failed " + e + "\n");  // one write
            return null;
        }
    }

    /**
     * Names the layer's desktop window after its activity and gives it the
     * launcher icon at the sizes the window's DPI asks for.
     */
    private static void applyIdentity(SurfaceControl layer, WindowManager.LayoutParams attrs) {
        try {
            int[] sizes = HostCompositor.iconSizes(layer);
            int big = sizes != null && sizes.length == 2 ? sizes[0] : 0;
            int small = sizes != null && sizes.length == 2 ? sizes[1] : 0;
            if (!HostCompositor.setIdentity(layer, windowLabel(attrs), iconPixels(attrs, big), big, iconPixels(attrs, small), small)) {
                HostLog.record("compositor.setIdentity failed");
            }
        } catch (RuntimeException e) {  // a layer released meanwhile: the window is gone
            HostLog.record("compositor.setIdentity " + e);
        }
    }

    /** Every desktop window again (a task label or the DPI changed). */
    private void refreshIdentities() {
        Map<SurfaceControl, WindowManager.LayoutParams> shown = new HashMap<>();
        synchronized (layers) {
            for (Map.Entry<IBinder, SurfaceControl> entry : layers.entrySet()) {
                if (parentOf(entry.getKey()) == null) {
                    WindowManager.LayoutParams p = new WindowManager.LayoutParams();
                    WindowManager.LayoutParams attrs = params.get(entry.getKey());
                    if (attrs != null) {
                        p.copyFrom(attrs);
                    }
                    shown.put(entry.getValue(), p);
                }
            }
        }
        for (Map.Entry<SurfaceControl, WindowManager.LayoutParams> entry : shown.entrySet()) {
            applyIdentity(entry.getKey(), entry.getValue());
        }
    }

    private void resize(int layerId, int width, int height) {
        IWindow window = null;
        java.util.List<IBinder> over = new java.util.ArrayList<>();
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
                    over = activitiesOver(entry.getKey());
                }
            }
        }
        if (window == null) {
            return;
        }
        HostLog.record("session.resized " + width + "x" + height);
        sendResized(window, new Rect(0, 0, width, height));
        for (IBinder key : over) {
            layoutAgain(key);
        }
    }

    private static void sendResized(IWindow window, Rect bounds) {
        android.window.ClientWindowFrames frames = new android.window.ClientWindowFrames();
        frames.frame.set(bounds);
        frames.displayFrame.set(bounds);
        frames.parentFrame.set(bounds);
        frames.compatScale = 1f;
        android.util.MergedConfiguration merged = new android.util.MergedConfiguration(
                HostActivityLauncher.windowConfiguration(bounds.width(), bounds.height()), new Configuration());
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
            Rect attached;
            synchronized (layers) {
                attached = attachedFrame(key);
            }
            if (attached != null) {
                outAttachedFrame.set(attached);
            } else {
                // Invalid, as the window manager answers: not laid out in another
                // window's frame. An empty one is a frame of no size, and the
                // app's own layout of a window as wide as its parent (a Compose
                // dialog) then gave it one pixel (Metrolist's account window).
                outAttachedFrame.set(0, 0, -1, -1);
            }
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
        if (p == null || p.token == null) {
            return null;
        }
        if (p.type == WindowManager.LayoutParams.TYPE_BASE_APPLICATION) {
            // A translucent or floating activity over another one is shown in
            // that one's desktop window, which stays visible under it.
            IBinder below = HostTask.below(p.token);
            IBinder window = below == null ? null : baseWindow(below, key);
            return window != null && layers.containsKey(window) ? window : null;
        }
        if (p.type >= WindowManager.LayoutParams.FIRST_SUB_WINDOW && p.type <= WindowManager.LayoutParams.LAST_SUB_WINDOW) {
            return p.token != key && layers.containsKey(p.token) ? p.token : null;
        }
        IBinder window = baseWindow(p.token, key);
        return window != null && layers.containsKey(window) ? window : null;
    }

    /** The frame of the window a sub-window is laid out in, as the window manager reports it; else null. Under the layers lock. */
    private Rect attachedFrame(IBinder key) {
        WindowManager.LayoutParams p = params.get(key);
        if (p == null || p.type < WindowManager.LayoutParams.FIRST_SUB_WINDOW || p.type > WindowManager.LayoutParams.LAST_SUB_WINDOW
                || p.type == WindowManager.LayoutParams.TYPE_APPLICATION_ATTACHED_DIALOG) {
            return null;
        }
        return p.token == key ? null : frames.get(p.token);
    }

    /** The activity's own window (shown or not yet), other than {@code key}; null without one. Under the layers lock. */
    private IBinder baseWindow(IBinder activityToken, IBinder key) {
        for (Map.Entry<IBinder, WindowManager.LayoutParams> e : params.entrySet()) {
            if (e.getKey() != key && e.getValue().type == WindowManager.LayoutParams.TYPE_BASE_APPLICATION
                    && e.getValue().token == activityToken) {
                return e.getKey();
            }
        }
        return null;
    }

    /**
     * A dialog an activity shows in onCreate is laid out before the activity's
     * own window, which was added after it. The window manager puts the dialog
     * above it all the same: the activity's desktop window is made now, and
     * its own first layout finds it (Webmini's question was hidden behind the
     * activity's window).
     */
    private void presentUnder(IBinder key) {
        SurfaceControl layer;
        WindowManager.LayoutParams p;
        synchronized (layers) {
            WindowManager.LayoutParams dialog = params.get(key);
            if (dialog == null || dialog.token == null || layers.containsKey(key)
                    || dialog.type <= WindowManager.LayoutParams.TYPE_BASE_APPLICATION
                    || dialog.type > WindowManager.LayoutParams.LAST_APPLICATION_WINDOW) {
                return;
            }
            IBinder window = baseWindow(dialog.token, key);
            if (window == null || layers.containsKey(window) || parentOf(window) != null) {
                return;
            }
            p = params.get(window);
            Rect frame = bounds(window);
            String title = String.valueOf(p.getTitle());
            layer = layer(title, frame, p.format);
            InputChannel server;
            synchronized (inputChannels) {
                server = inputChannels.get(window);
            }
            if (!HostCompositor.present(layer, title, packageName(), server)) {
                HostLog.record("compositor.present failed " + title);
                layer.release();
                return;
            }
            layers.put(window, layer);
            frames.put(window, new Rect(frame));
            early.add(window);
        }
        HostLog.record("session.presentUnder");
        applyIdentity(layer, p);
    }

    private static SurfaceControl layer(String title, Rect frame, int format) {
        return new SurfaceControl.Builder().setName(title).setBLASTLayer()
                .setBufferSize(frame.width(), frame.height()).setFormat(format).build();
    }

    /** Asks a window to lay itself out again (IWindow.resized, forced), as the window manager does. */
    private void layoutAgain(IBinder key) {
        IWindow window;
        Rect bounds;
        synchronized (layers) {
            window = windows.get(key);
            IBinder root = key;
            for (IBinder up = parentOf(root); up != null; up = parentOf(root)) {
                root = up;
            }
            bounds = bounds(root);
        }
        if (window != null) {
            sendResized(window, bounds);
        }
    }

    /** The activity windows shown in this one (translucent activities over it). Under the layers lock. */
    private java.util.List<IBinder> activitiesOver(IBinder key) {
        java.util.List<IBinder> result = new java.util.ArrayList<>();
        for (Map.Entry<IBinder, WindowManager.LayoutParams> e : params.entrySet()) {
            if (e.getValue().type == WindowManager.LayoutParams.TYPE_BASE_APPLICATION && layers.containsKey(e.getKey())
                    && parentOf(e.getKey()) == key) {
                result.add(e.getKey());
            }
        }
        return result;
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
        }
        if (viewVisibility == View.VISIBLE && HostActivityLauncher.presentWindows()) {
            presentUnder(key);
        }
        synchronized (layers) {
            parent = parentOf(key);
        }
        // The desktop window everything of this activity is laid out in, and
        // the frame this window is attached to: a popup of a dialog (a menu or
        // tooltip in it) is placed by the dialog's frame, kept in that window.
        IBinder root = key;
        Rect attached = null;
        synchronized (layers) {
            for (IBinder up = parentOf(root); up != null; up = parentOf(root)) {
                root = up;
            }
            if (parent != null && parent != root && frames.get(parent) != null) {
                attached = new Rect(frames.get(parent));
            }
        }
        Rect container = bounds(root);
        if (attached == null) {
            attached = container;
        }
        Rect frame;
        if (parent == null) {
            frame = new Rect(container);
        } else {
            int pw = container.width();
            int ph = container.height();
            int w = p.width == WindowManager.LayoutParams.MATCH_PARENT ? attached.width()
                    : requestedWidth > 0 ? requestedWidth : p.width > 0 ? p.width : pw;
            int h = p.height == WindowManager.LayoutParams.MATCH_PARENT ? attached.height()
                    : requestedHeight > 0 ? requestedHeight : p.height > 0 ? p.height : ph;
            w = Math.max(1, Math.min(w, pw));
            h = Math.max(1, Math.min(h, ph));
            frame = new Rect();
            android.view.Gravity.apply(p.gravity, w, h, attached, p.x, p.y, frame);
            frame.offsetTo(Math.max(0, Math.min(frame.left, pw - w)), Math.max(0, Math.min(frame.top, ph - h)));
        }
        outRelayoutResult.frames.frame.set(frame);
        outRelayoutResult.frames.displayFrame.set(container);
        outRelayoutResult.frames.parentFrame.set(attached);
        synchronized (layers) {
            Rect laidOutIn = attachedFrame(key);
            if (laidOutIn != null) {
                if (outRelayoutResult.frames.attachedFrame == null) {
                    outRelayoutResult.frames.attachedFrame = new Rect();
                }
                outRelayoutResult.frames.attachedFrame.set(laidOutIn);
            }
        }
        outRelayoutResult.frames.compatScale = 1f;
        Configuration config = HostActivityLauncher.windowConfiguration(container.width(), container.height());
        outRelayoutResult.mergedConfiguration.setConfiguration(config, new Configuration());
        outRelayoutResult.insetsState.setDisplayFrame(container);
        outRelayoutResult.syncSeqId = lastSyncSeqId;
        int result = 0;
        SurfaceControl presentedLayer = null;
        synchronized (layers) {
            SurfaceControl layer = layers.get(key);
            SurfaceControl parentLayer = parent != null ? layers.get(parent) : null;
            if (viewVisibility == View.VISIBLE && HostActivityLauncher.presentWindows()) {
                if (layer == null) {
                    String title = attrs != null ? String.valueOf(attrs.getTitle()) : "window";
                    layer = layer(title, frame, attrs != null ? attrs.format : android.graphics.PixelFormat.OPAQUE);
                    layers.put(key, layer);
                    InputChannel server;
                    synchronized (inputChannels) {
                        server = inputChannels.get(key);
                    }
                    // A top-level window's desktop window is named after its
                    // activity (set again with its icon below) and belongs to
                    // the app's taskbar button.
                    boolean presented = parentLayer != null
                            ? HostCompositor.presentChild(layer, server, parentLayer, frame.left, frame.top, frame.width(),
                                    frame.height(), p.surfaceInsets.left, p.surfaceInsets.top, p.flags, p.dimAmount)
                            : HostCompositor.present(layer, title, packageName(), server);
                    if (!presented) {
                        HostLog.record("compositor.present failed " + title);
                    } else if (parentLayer == null) {
                        presentedLayer = layer;
                    }
                    result |= WindowManagerGlobal.RELAYOUT_RES_FIRST_TIME | WindowManagerGlobal.RELAYOUT_RES_SURFACE_CHANGED;
                } else {
                    if (early.remove(key)) {
                        result |= WindowManagerGlobal.RELAYOUT_RES_FIRST_TIME | WindowManagerGlobal.RELAYOUT_RES_SURFACE_CHANGED;
                    }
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
                if (layer != null && viewVisibility != View.VISIBLE && parent == null
                        && p.type == WindowManager.LayoutParams.TYPE_BASE_APPLICATION && HostTask.parked(p.token)) {
                    // Minimised: the window keeps its place in the taskbar and
                    // its last picture; the app gets a new surface when it is
                    // shown again.
                    early.add(key);
                } else if (layer != null && viewVisibility != View.VISIBLE && HostActivityLauncher.interactive()) {
                    // Product run: a window the app hides (its activity
                    // stopped behind another) leaves the desktop; showing it
                    // again presents a new layer and Win32 window.
                    layers.remove(key);
                    frames.remove(key);
                    early.remove(key);
                    hidden.add(layer);
                }
            }
        }
        for (SurfaceControl gone : drainHidden()) {
            HostCompositor.dismiss(gone);
            gone.release();
        }
        if (presentedLayer != null) {
            applyIdentity(presentedLayer, p);
        }
        return result;
    }

    /**
     * A shown window that keeps its place or its size: ViewRootImpl works the
     * frame out itself and only tells the window manager. The window is laid
     * out here as well, or a list that grows would stay in its old frame.
     */
    @Override
    public void relayoutAsync(IWindow window, WindowManager.LayoutParams attrs, int requestedWidth, int requestedHeight,
            int viewVisibility, int flags, int seq, int lastSyncSeqId) {
        synchronized (layers) {
            IBinder key = window.asBinder();
            if (!layers.containsKey(key) || early.contains(key)) {
                return;
            }
        }
        WindowRelayoutResult result = new WindowRelayoutResult();
        relayout(window, attrs, requestedWidth, requestedHeight, viewVisibility, flags, seq, lastSyncSeqId, result);
        result.surfaceControl.release();
    }

    /** The app drew a frame into its layer; the first one completes the window's first draw. */
    @Override
    public void finishDrawing(IWindow window, SurfaceControl.Transaction postDrawTransaction, int seqId) {
        HostLog.record("session.finishDrawing seq=" + seqId);
        SurfaceControl layer;
        boolean first;
        synchronized (layers) {
            layer = layers.get(window.asBinder());
            WindowManager.LayoutParams p = params.get(window.asBinder());
            first = layer != null && p != null && p.type == WindowManager.LayoutParams.TYPE_BASE_APPLICATION
                    && parentOf(window.asBinder()) == null && drawn.add(layer);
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
        // The test runs compare what the window shows with what the app drew.
        // Never in a product run: the comparison keeps the app's main thread
        // until the two agree, which an app that goes on drawing into its own
        // surface (Flutter, games) may never do (25 seconds of no response).
        final boolean compare = !HostActivityLauncher.interactive();
        if (layer != null && !compare) {
            HostCompositor.showFrame(layer);
            if (first) {
                HostTask.drawn();
            }
        }
        int[] frame = layer != null && compare ? HostCompositor.capture(layer) : null;
        int[] shown = layer != null && compare ? HostCompositor.readWindow(layer) : null;
        if (frame != null) {
            HostLog.record("compositor.frame " + frame[0] + "x" + frame[1] + " #" + frame[2] + " colors=" + frame[3]
                    + " commits=" + frame[4] + " flags=" + frame[5]);
        }
        if (shown != null) {
            HostLog.record("compositor.window " + shown[0] + "x" + shown[1] + " equal=" + shown[2] + " visible=" + shown[3]);
        }
        // The shown window is the top window: the window manager focuses it.
        // One that takes no focus (a toast, a list of suggestions) leaves it
        // where it was, unless it is the activity's own window.
        boolean focusable;
        synchronized (layers) {
            WindowManager.LayoutParams p = params.get(window.asBinder());
            focusable = p == null || (p.flags & WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE) == 0
                    || p.type == WindowManager.LayoutParams.TYPE_BASE_APPLICATION || !HostActivityLauncher.interactive();
        }
        if (layer != null && focusable && !HostCompositor.focus(layer, true)) {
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
        java.util.List<IBinder> left;
        synchronized (layers) {
            // A translucent activity that outlives the one below it gets a
            // desktop window of its own at its next layout.
            left = activitiesOver(clientToken);
            for (IBinder key : left) {
                hidden.add(layers.remove(key));
                frames.remove(key);
            }
            early.remove(clientToken);
            layer = layers.remove(clientToken);
            windows.remove(clientToken);
            sizes.remove(clientToken);
            params.remove(clientToken);
            frames.remove(clientToken);
        }
        for (SurfaceControl gone : drainHidden()) {
            HostCompositor.dismiss(gone);
            gone.release();
        }
        if (layer != null) {
            HostCompositor.dismiss(layer);
            layer.release();
        }
        for (IBinder key : left) {
            layoutAgain(key);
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
