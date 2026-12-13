// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IUiModeManager;
import android.app.IUiModeManagerCallback;
import android.app.UiModeManager;
import android.content.res.Configuration;
import android.os.Binder;
import android.os.IBinder;

/**
 * Host side of {@code IUiModeManager} ({@code uimode}), which
 * {@link UiModeManager} needs (without it the manager is null: Etar failed).
 * The window is an ordinary desktop window: UI mode type normal, no car mode
 * or projection, night mode off (the configuration's uiMode is night-no). An
 * app may set its own application night mode, as UiModeManagerService keeps
 * it for the app; the system night mode cannot be changed by an app.
 */
final class HostUiModeManager extends IUiModeManager.Default {
    static final String DESCRIPTOR = "android.app.IUiModeManager";
    static final String SERVICE = "uimode";
    private final Binder binder = new Binder(DESCRIPTOR);
    private int applicationNightMode = UiModeManager.MODE_NIGHT_NO;

    HostUiModeManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public void addCallback(IUiModeManagerCallback callback) {}

    @Override
    public int getCurrentModeType() {
        return Configuration.UI_MODE_TYPE_NORMAL;
    }

    @Override
    public int getNightMode() {
        return UiModeManager.MODE_NIGHT_NO;
    }

    @Override
    public synchronized void setApplicationNightMode(int mode) {
        applicationNightMode = mode;
        HostLog.record("uimode.setApplicationNightMode " + mode);
    }

    @Override
    public void setNightMode(int mode) {
        throw new SecurityException("Changing the system night mode needs MODIFY_DAY_NIGHT_MODE");
    }

    @Override
    public boolean isUiModeLocked() {
        return true;
    }

    @Override
    public boolean isNightModeLocked() {
        return true;
    }

    @Override
    public int getNightModeCustomType() {
        return UiModeManager.MODE_NIGHT_CUSTOM_TYPE_UNKNOWN;
    }

    @Override
    public float getContrast() {
        return 0f;
    }
}
