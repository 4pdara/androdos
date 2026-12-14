// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IWallpaperManager;
import android.os.Binder;
import android.os.IBinder;
import android.os.IDeviceIdleController;
import android.os.PowerManager;

/**
 * Two services the registry builds managers from, for which the Windows host
 * has nothing to manage (run 49236705704):
 * <ul>
 * <li>{@code deviceidle} ({@code IDeviceIdleController}): there is no device
 * idle (doze) on the host, so no app is restricted by it: the app is answered
 * as on the power-save allowlist (exempt), which is what
 * {@link PowerManager#isIgnoringBatteryOptimizations} reports (Etar got a null
 * DeviceIdleManager service). The allowlists themselves name the app alone.</li>
 * <li>{@code wallpaper} ({@code IWallpaperManager}, {@link Wallpaper}): there is
 * no Android wallpaper: no colors, no wallpaper file, not supported (Read You's
 * theme read WallpaperManager's colors with no service behind it).</li>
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

    /** {@code IWallpaperManager} ({@code wallpaper}): no wallpaper (the defaults: no colors, no file, not supported). */
    static final class Wallpaper extends IWallpaperManager.Default {
        static final String DESCRIPTOR = "android.app.IWallpaperManager";
        static final String SERVICE = "wallpaper";
        private final Binder binder = new Binder(DESCRIPTOR);

        Wallpaper() {
            binder.attachInterface(this, DESCRIPTOR);
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }
    }
}
