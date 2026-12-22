// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.hardware.display.IDisplayManager;
import android.hardware.display.IDisplayManagerCallback;
import android.os.Binder;
import android.os.IBinder;
import android.view.Display;
import android.view.DisplayInfo;

/**
 * Host side of {@code IDisplayManager} ({@code display}): one logical display,
 * the Windows monitor the app's windows open on. Windows' display scale is
 * the display density, as a phone's: 160 dpi at 100% (96 DPI), 200 at 125%,
 * 240 at 150%, 320 at 200% (160 x DPI / 96); sizes are physical pixels. The
 * display is 1280x800 pixels at 100% and keeps that logical size (1280x800
 * dp) at other scales (1920x1200 pixels at 150%), as Windows keeps a window's
 * logical size on a monitor with another scale. A window moved to such a
 * monitor changes the density and the display's pixel size
 * (HostWindowSession.desktopDpiChanged).
 *
 * <p>Window modes (run-app {@code --window}, art/framework/WINDOW-HOST.md
 * "Window modes"): the display is the device the app runs on, so a mode
 * sizes the display and the app's first window opens at that size; the app
 * gets it the Android way (DisplayInfo, Configuration orientation,
 * screenWidthDp/screenHeightDp, smallestScreenWidthDp, screenLayout).
 * Phone: 412x915 dp, tablet: 1280x800 dp, both kept inside the monitor's
 * work area; regular: 1280x800 dp as before; full screen: the monitor.
 * Automatic is phone, on its side for an app whose launcher activity is
 * locked to landscape; regular only for one that declares itself for
 * tablets alone (supports-screens without normal screens, as the original
 * PackageParser resolved it). A size the user
 * gave the window on an earlier run (saved by the engine per app and mode)
 * replaces the mode's size.
 */
final class HostDisplayManager extends IDisplayManager.Default {
    /** No wireless display; MediaRouter's constructor reads the state without a null check. */
    @Override
    public android.hardware.display.WifiDisplayStatus getWifiDisplayStatus() {
        return new android.hardware.display.WifiDisplayStatus();
    }

    static final String DESCRIPTOR = "android.hardware.display.IDisplayManager";
    /** The display's size at 100% (96 DPI). */
    static final int BASE_WIDTH = 1280;
    static final int BASE_HEIGHT = 800;
    /** The phone mode's display (a common phone: 412x915 dp, portrait). */
    static final int PHONE_WIDTH = 412;
    static final int PHONE_HEIGHT = 915;
    /** The tablet mode's display (1280x800 dp, landscape). */
    static final int TABLET_WIDTH = 1280;
    static final int TABLET_HEIGHT = 800;
    private static final Object LOCK = new Object();
    // The Windows DPI of the display's monitor.
    private static int dpi = 96;
    // The display's logical size (dp at 160 dpi, i.e. pixels at 96 DPI).
    private static int baseWidth = BASE_WIDTH;
    private static int baseHeight = BASE_HEIGHT;
    // An exact pixel size at one DPI (full screen, a restored or clamped
    // window), used while the display keeps that DPI; 0: from the dp size.
    private static int pixelWidth;
    private static int pixelHeight;
    private static int pixelDpi;

    /** The primary monitor's effective DPI (framework_surface.cpp). */
    private static native int nativeMonitorDpi();

    /**
     * The first window's monitor and size for a window mode
     * (framework_surface.cpp): kind 0 regular, 1 phone or tablet (kept in
     * the work area), 2 full screen; the size in dp. Returns {DPI, width,
     * height (pixels), restored (the size the user gave the window on an
     * earlier run), clamped (made smaller to fit the work area)}.
     */
    private static native int[] nativeWindowPlan(int kind, int widthDp, int heightDp);

    /**
     * The window mode run-app gave the app process (its Windows environment's
     * ANDRODOS_WINDOW, read natively: the app's own environment is the
     * guest's), or null.
     */
    private static native String nativeWindowMode();

    /** The window mode run-app was given, or null: the window as before modes. */
    static String requestedMode() {
        String mode = nativeWindowMode();
        if (mode == null) {
            return null;
        }
        switch (mode) {
            case "auto": case "phone": case "tablet": case "regular": case "fullscreen":
                return mode;
            default:
                return null;  // the engine forwards only these
        }
    }

    /**
     * What automatic gives an app, {mode, reason}: a phone, as the apps
     * expect; on its side for a launcher activity locked to landscape (most
     * games); the regular window only for an app that says it is for tablets
     * alone (supports-screens without normal screens).
     */
    static String[] automatic(android.content.pm.ActivityInfo launcher, android.content.pm.ApplicationInfo app) {
        int orientation = launcher != null ? launcher.screenOrientation : android.content.pm.ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED;
        switch (orientation) {
            case android.content.pm.ActivityInfo.SCREEN_ORIENTATION_PORTRAIT:
            case android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT:
            case android.content.pm.ActivityInfo.SCREEN_ORIENTATION_USER_PORTRAIT:
            case android.content.pm.ActivityInfo.SCREEN_ORIENTATION_REVERSE_PORTRAIT:
                return new String[] {"phone", "portrait-locked"};
            case android.content.pm.ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE:
            case android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE:
            case android.content.pm.ActivityInfo.SCREEN_ORIENTATION_USER_LANDSCAPE:
            case android.content.pm.ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE:
                return new String[] {"landscape", "landscape-locked"};
            default:
                break;
        }
        if (app != null && (app.flags & android.content.pm.ApplicationInfo.FLAG_SUPPORTS_NORMAL_SCREENS) == 0) {
            return new String[] {"regular", "tablets-only"};
        }
        return new String[] {"phone", "default"};
    }

    /**
     * At prepare: the display takes the DPI of the monitor the app's windows
     * open on, and the size of the window mode run-app was given (none: the
     * regular window on the primary monitor, as before modes).
     */
    static void start(android.content.pm.ActivityInfo launcher, android.content.pm.ApplicationInfo app) {
        String requested = requestedMode();
        if (launcher == null && "auto".equals(requested)) {
            requested = "phone";  // a system app's process: what others open of it are a phone's screens
        }
        if (requested == null) {
            int value = nativeMonitorDpi();
            synchronized (LOCK) {
                dpi = value > 0 ? value : 96;
            }
        } else {
            String mode = requested;
            String reason = "chosen";
            if ("auto".equals(requested)) {
                String[] automatic = automatic(launcher, app);
                mode = automatic[0];
                reason = automatic[1];
            }
            boolean side = "landscape".equals(mode);  // the phone on its side
            int kind = "fullscreen".equals(mode) ? 2 : "phone".equals(mode) || side || "tablet".equals(mode) ? 1 : 0;
            int widthDp = "phone".equals(mode) ? PHONE_WIDTH : side ? PHONE_HEIGHT : "tablet".equals(mode) ? TABLET_WIDTH : BASE_WIDTH;
            int heightDp = "phone".equals(mode) ? PHONE_HEIGHT : side ? PHONE_WIDTH : "tablet".equals(mode) ? TABLET_HEIGHT : BASE_HEIGHT;
            int[] plan = nativeWindowPlan(kind, widthDp, heightDp);
            if (plan == null || plan.length != 5 || plan[0] <= 0 || plan[1] <= 0 || plan[2] <= 0) {
                throw new IllegalStateException("No window plan for mode " + mode);
            }
            synchronized (LOCK) {
                dpi = plan[0];
                baseWidth = widthDp;
                baseHeight = heightDp;
                if (plan[1] != (widthDp * dpi + 48) / 96 || plan[2] != (heightDp * dpi + 48) / 96) {
                    pixelWidth = plan[1];
                    pixelHeight = plan[2];
                    pixelDpi = dpi;
                    baseWidth = Math.max(1, (plan[1] * 96 + dpi / 2) / dpi);
                    baseHeight = Math.max(1, (plan[2] * 96 + dpi / 2) / dpi);
                }
            }
            System.err.print("ANDRODOS_WINDOW_MODE requested=" + requested + " mode=" + mode + " reason=" + reason
                    + " size=" + plan[1] + "x" + plan[2] + " windows_dpi=" + plan[0] + " restored=" + plan[3]
                    + " clamped=" + plan[4] + "\n");  // one write
        }
        System.err.print("ANDRODOS_DISPLAY windows_dpi=" + windowsDpi() + " density=" + density()
                + " size=" + width() + "x" + height() + "\n");  // one write
    }

    /** Android's density for a Windows DPI: 160 x DPI / 96, rounded. */
    static int densityOf(int windowsDpi) {
        return (windowsDpi * android.util.DisplayMetrics.DENSITY_DEFAULT + 48) / 96;
    }

    static int windowsDpi() {
        synchronized (LOCK) {
            return dpi;
        }
    }

    /** The display density (DisplayMetrics.densityDpi, Configuration.densityDpi). */
    static int density() {
        return densityOf(windowsDpi());
    }

    /** A window moved to a monitor with another DPI; returns whether the density changed. */
    static boolean setWindowsDpi(int value) {
        if (value <= 0) {
            return false;
        }
        synchronized (LOCK) {
            boolean changed = densityOf(value) != densityOf(dpi);
            dpi = value;
            return changed;
        }
    }

    static int width() {
        synchronized (LOCK) {
            return pixelDpi == dpi && pixelWidth > 0 ? pixelWidth : (baseWidth * dpi + 48) / 96;
        }
    }

    static int height() {
        synchronized (LOCK) {
            return pixelDpi == dpi && pixelHeight > 0 ? pixelHeight : (baseHeight * dpi + 48) / 96;
        }
    }

    private final Binder binder = new Binder(DESCRIPTOR);

    HostDisplayManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public DisplayInfo getDisplayInfo(int displayId) {
        HostLog.record("display.getDisplayInfo " + displayId);
        if (displayId != Display.DEFAULT_DISPLAY) {
            return null;
        }
        DisplayInfo info = new DisplayInfo();
        info.displayId = Display.DEFAULT_DISPLAY;
        info.layerStack = 0;
        info.type = Display.TYPE_INTERNAL;
        info.name = "AndroDos";
        info.uniqueId = "androdos:0";
        int width = width();
        int height = height();
        int density = density();
        info.appWidth = width;
        info.appHeight = height;
        info.logicalWidth = width;
        info.logicalHeight = height;
        // As DisplayContent reports them: the short and the long side.
        info.smallestNominalAppWidth = Math.min(width, height);
        info.smallestNominalAppHeight = Math.min(width, height);
        info.largestNominalAppWidth = Math.max(width, height);
        info.largestNominalAppHeight = Math.max(width, height);
        info.modeId = 1;
        info.defaultModeId = 1;
        info.supportedModes = new Display.Mode[] {new Display.Mode(1, width, height, 60f)};
        info.logicalDensityDpi = density;
        info.physicalXDpi = density;
        info.physicalYDpi = density;
        info.state = Display.STATE_ON;
        info.ownerUid = 1000;
        return info;
    }

    /** The composer's overlay support for the display: its default (A5: HardwareRenderer's display info). */
    @Override
    public android.hardware.OverlayProperties getOverlaySupport() {
        HostLog.record("display.getOverlaySupport");
        return android.hardware.OverlayProperties.getDefault();
    }

    @Override
    public int[] getDisplayIds(boolean includeDisabled) {
        HostLog.record("display.getDisplayIds");
        return new int[] {Display.DEFAULT_DISPLAY};
    }

    @Override
    public void registerCallback(IDisplayManagerCallback callback) {
        HostLog.record("display.registerCallback");
    }

    @Override
    public void registerCallbackWithEventMask(IDisplayManagerCallback callback, long eventsMask) {
        HostLog.record("display.registerCallbackWithEventMask");
    }
}
