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
 * DeviceIdleManager service). The allowlists themselves name the app, and
 * the system apps the system configuration allows in power save
 * ({@code allow-in-power-save}, read by SystemConfig: {@link HostSystemApps}).</li>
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

    private String[] full() {
        java.util.List<String> names = new java.util.ArrayList<>(HostSystemApps.powerSaveAllowlist());
        names.add(0, packageName);
        return names.toArray(new String[0]);
    }

    @Override
    public boolean isPowerSaveWhitelistApp(String name) {
        return packageName.equals(name) || HostSystemApps.powerSaveAllowlist().contains(name);
    }

    @Override
    public boolean isPowerSaveWhitelistExceptIdleApp(String name) {
        return isPowerSaveWhitelistApp(name);
    }

    @Override
    public String[] getFullPowerWhitelist() {
        return full();
    }

    @Override
    public String[] getFullPowerWhitelistExceptIdle() {
        return full();
    }

    @Override
    public String[] getUserPowerWhitelist() {
        return new String[] {packageName};
    }

    @Override
    public String[] getSystemPowerWhitelist() {
        return HostSystemApps.powerSaveAllowlist().toArray(new String[0]);
    }

    @Override
    public String[] getSystemPowerWhitelistExceptIdle() {
        return getSystemPowerWhitelist();
    }

    @Override
    public String[] getRemovedSystemPowerWhitelistApps() {
        return new String[0];
    }
}
