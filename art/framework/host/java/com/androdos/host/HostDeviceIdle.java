// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.IBinder;
import android.os.IDeviceIdleController;
import android.os.PowerManager;

/**
 * A service the registry builds a manager from, for which the Windows host
 * has nothing to manage (run 49236705704):
 * <ul>
 * <li>{@code deviceidle} ({@code IDeviceIdleController}): there is no device
 * idle (doze) on the host, so no app is restricted by it: the app is answered
 * as on the power-save allowlist (exempt), which is what
 * {@link PowerManager#isIgnoringBatteryOptimizations} reports (Etar got a null
 * DeviceIdleManager service). The allowlists themselves name the app alone.</li>
 * <li>The {@code wallpaper} service is {@link HostWallpaperManager}.</li>
 * </ul>
 */
final class HostDeviceIdle extends IDeviceIdleController.Default {
    static final String DESCRIPTOR = "android.os.IDeviceIdleController";
    static final String SERVICE = "deviceidle";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final String packageName;

    HostDeviceIdle(String packageName) {
        this.packageName = packageName;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public boolean isPowerSaveWhitelistApp(String name) {
        return packageName.equals(name);
    }

    @Override
    public boolean isPowerSaveWhitelistExceptIdleApp(String name) {
        return packageName.equals(name);
    }

    @Override
    public String[] getFullPowerWhitelist() {
        return new String[] {packageName};
    }

    @Override
    public String[] getFullPowerWhitelistExceptIdle() {
        return new String[] {packageName};
    }

    @Override
    public String[] getUserPowerWhitelist() {
        return new String[] {packageName};
    }

    @Override
    public String[] getSystemPowerWhitelist() {
        return new String[0];
    }

    @Override
    public String[] getSystemPowerWhitelistExceptIdle() {
        return new String[0];
    }

    @Override
    public String[] getRemovedSystemPowerWhitelistApps() {
        return new String[0];
    }
}
