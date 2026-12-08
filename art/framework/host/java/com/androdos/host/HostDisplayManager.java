// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.hardware.display.IDisplayManager;
import android.hardware.display.IDisplayManagerCallback;
import android.os.Binder;
import android.os.IBinder;
import android.view.Display;
import android.view.DisplayInfo;

/**
 * Host side of {@code IDisplayManager} ({@code display}): one logical display.
 * A1 uses a fixed size; A2 sizes it from the Windows window.
 */
final class HostDisplayManager extends IDisplayManager.Default {
    static final String DESCRIPTOR = "android.hardware.display.IDisplayManager";
    static final int WIDTH = 1280;
    static final int HEIGHT = 800;
    static final int DENSITY = 160;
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
        info.appWidth = WIDTH;
        info.appHeight = HEIGHT;
        info.logicalWidth = WIDTH;
        info.logicalHeight = HEIGHT;
        info.smallestNominalAppWidth = HEIGHT;
        info.smallestNominalAppHeight = HEIGHT;
        info.largestNominalAppWidth = WIDTH;
        info.largestNominalAppHeight = WIDTH;
        info.modeId = 1;
        info.defaultModeId = 1;
        info.supportedModes = new Display.Mode[] {new Display.Mode(1, WIDTH, HEIGHT, 60f)};
        info.logicalDensityDpi = DENSITY;
        info.physicalXDpi = DENSITY;
        info.physicalYDpi = DENSITY;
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
