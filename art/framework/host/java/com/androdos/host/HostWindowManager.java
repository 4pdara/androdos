// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.graphics.Point;
import android.os.Binder;
import android.os.IBinder;
import android.view.Display;
import android.view.IWindowManager;
import android.view.IWindowSession;
import android.view.IWindowSessionCallback;
import android.view.Surface;

/**
 * Host side of {@code IWindowManager} ({@code window}) for one desktop window
 * on the single AndroDos display: no navigation bar, no keyguard, rotation 0,
 * animations at normal speed. Sessions are {@link HostWindowSession}, which
 * accept window calls; drawing the window on Windows is A2.
 */
final class HostWindowManager extends IWindowManager.Default {
    static final String DESCRIPTOR = "android.view.IWindowManager";
    private final Binder binder = new Binder(DESCRIPTOR);

    /**
     * The display's touch mode, as the window manager keeps it: it starts as
     * the device configures ({@code config_defaultInTouchMode}), a window
     * that enters or leaves it (a touch, a key) tells the window manager, and
     * every window added later starts in it. Without it each new window would
     * start outside touch mode and get a default focus (its first focusable
     * view, such as a toolbar button) instead of the view the app focuses.
     */
    private static volatile Boolean touchMode;

    static boolean inTouchMode() {
        Boolean mode = touchMode;
        if (mode == null) {
            boolean configured = true;
            try {
                configured = android.content.res.Resources.getSystem()
                        .getBoolean(com.android.internal.R.bool.config_defaultInTouchMode);
            } catch (RuntimeException e) {
                HostLog.record("window.touchMode default unavailable " + e);
            }
            touchMode = mode = configured;
        }
        return mode;
    }

    @Override
    public void setInTouchMode(boolean inTouch, int displayId) {
        if (inTouchMode() != inTouch) {
            HostLog.record("window.setInTouchMode " + inTouch + " display=" + displayId);
        }
        touchMode = inTouch;
    }

    @Override
    public void setInTouchModeOnAllDisplays(boolean inTouch) {
        setInTouchMode(inTouch, Display.DEFAULT_DISPLAY);
    }

    @Override
    public boolean isInTouchMode(int displayId) {
        return inTouchMode();
    }

    HostWindowManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public IWindowSession openSession(IWindowSessionCallback callback) {
        HostLog.record("window.openSession");
        return new HostWindowSession();
    }

    @Override
    public boolean hasNavigationBar(int displayId) {
        HostLog.record("window.hasNavigationBar " + displayId);
        return false;
    }

    @Override
    public float getCurrentAnimatorScale() {
        return 1f;
    }

    @Override
    public boolean isKeyguardLocked() {
        return false;
    }

    @Override
    public int getDefaultDisplayRotation() {
        return Surface.ROTATION_0;
    }

    private static void size(int displayId, Point out) {
        if (displayId == Display.DEFAULT_DISPLAY && out != null) {
            out.set(HostDisplayManager.width(), HostDisplayManager.height());
        }
    }

    @Override
    public void getInitialDisplaySize(int displayId, Point out) {
        size(displayId, out);
    }

    @Override
    public void getBaseDisplaySize(int displayId, Point out) {
        size(displayId, out);
    }

    @Override
    public int getInitialDisplayDensity(int displayId) {
        return displayId == Display.DEFAULT_DISPLAY ? HostDisplayManager.density() : -1;
    }

    @Override
    public int getBaseDisplayDensity(int displayId) {
        return getInitialDisplayDensity(displayId);
    }
}
