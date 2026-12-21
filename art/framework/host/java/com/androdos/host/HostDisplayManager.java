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
 */
final class HostDisplayManager extends IDisplayManager.Default {
    static final String DESCRIPTOR = "android.hardware.display.IDisplayManager";
    /** The display's size at 100% (96 DPI). */
    static final int BASE_WIDTH = 1280;
    static final int BASE_HEIGHT = 800;
    private static final Object LOCK = new Object();
    // The Windows DPI of the display's monitor.
    private static int dpi = 96;

    /** The primary monitor's effective DPI (framework_surface.cpp). */
    private static native int nativeMonitorDpi();

    /** At prepare: the display takes the DPI of the monitor the app's windows open on. */
    static void start() {
        int value = nativeMonitorDpi();
        synchronized (LOCK) {
            dpi = value > 0 ? value : 96;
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
            return (BASE_WIDTH * dpi + 48) / 96;
        }
    }

    static int height() {
        synchronized (LOCK) {
            return (BASE_HEIGHT * dpi + 48) / 96;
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
        info.smallestNominalAppWidth = height;
        info.smallestNominalAppHeight = height;
        info.largestNominalAppWidth = width;
        info.largestNominalAppHeight = width;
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
