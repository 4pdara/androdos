// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.IBinder;
import android.os.IPowerManager;
import android.os.IWakeLockCallback;
import android.os.PowerManager;
import android.os.PowerSaveState;
import android.os.WorkSource;

import java.util.HashMap;
import java.util.Map;

/**
 * Host side of {@code IPowerManager} ({@code power}), which
 * {@link PowerManager} needs (without it the manager is null and an app's
 * first {@code newWakeLock}/{@code isInteractive} throws). The app runs while
 * its window is open on an awake Windows session, so: the display is
 * interactive, there is no battery saver, device idle (doze) or low power
 * standby, and wake locks are held and released as PowerManagerService keeps
 * them (by token, with the level checked) without changing anything on the
 * PC: Windows decides when it sleeps. A proximity wake lock is not supported
 * (no proximity sensor), as on devices without one.
 */
final class HostPowerManager extends IPowerManager.Default {
    static final String DESCRIPTOR = "android.os.IPowerManager";
    static final String SERVICE = "power";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final Map<IBinder, String> wakeLocks = new HashMap<>();

    HostPowerManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static boolean supported(int level) {
        switch (level & PowerManager.WAKE_LOCK_LEVEL_MASK) {
            case PowerManager.PARTIAL_WAKE_LOCK:
            case PowerManager.SCREEN_DIM_WAKE_LOCK:
            case PowerManager.SCREEN_BRIGHT_WAKE_LOCK:
            case PowerManager.FULL_WAKE_LOCK:
            case PowerManager.DOZE_WAKE_LOCK:
            case PowerManager.DRAW_WAKE_LOCK:
                return true;
            default:
                return false;
        }
    }

    @Override
    public void acquireWakeLock(IBinder lock, int flags, String tag, String packageName, WorkSource ws, String historyTag, int displayId, IWakeLockCallback callback) {
        if (lock == null) {
            throw new IllegalArgumentException("lock must not be null");
        }
        if (!supported(flags)) {
            throw new IllegalArgumentException("Wake lock level not supported: " + flags);
        }
        boolean added;
        synchronized (wakeLocks) {
            added = wakeLocks.put(lock, tag) == null;
        }
        if (added) {
            HostLog.record("power.acquireWakeLock " + (flags & PowerManager.WAKE_LOCK_LEVEL_MASK));
        }
    }

    @Override
    public void acquireWakeLockWithUid(IBinder lock, int flags, String tag, String packageName, int uid, int displayId, IWakeLockCallback callback) {
        acquireWakeLock(lock, flags, tag, packageName, null, null, displayId, callback);
    }

    @Override
    public void acquireWakeLockAsync(IBinder lock, int flags, String tag, String packageName, WorkSource ws, String historyTag) {
        acquireWakeLock(lock, flags, tag, packageName, ws, historyTag, -1, null);
    }

    @Override
    public void releaseWakeLock(IBinder lock, int flags) {
        synchronized (wakeLocks) {
            wakeLocks.remove(lock);
        }
    }

    @Override
    public void releaseWakeLockAsync(IBinder lock, int flags) {
        releaseWakeLock(lock, flags);
    }

    @Override
    public boolean isWakeLockLevelSupported(int level) {
        return supported(level);
    }

    @Override
    public boolean isWakeLockLevelSupportedWithDisplayId(int level, int displayId) {
        return supported(level);
    }

    @Override
    public boolean isInteractive() {
        return true;
    }

    @Override
    public boolean isPowerSaveMode() {
        return false;
    }

    @Override
    public PowerSaveState getPowerSaveState(int serviceType) {
        return new PowerSaveState.Builder().setBatterySaverEnabled(false).setGlobalBatterySaverEnabled(false).setBrightnessFactor(1f).build();
    }

    @Override
    public boolean isBatterySaverSupported() {
        return false;
    }

    @Override
    public boolean isDeviceIdleMode() {
        return false;
    }

    @Override
    public boolean isLightDeviceIdleMode() {
        return false;
    }

    @Override
    public boolean isLowPowerStandbySupported() {
        return false;
    }

    @Override
    public boolean isLowPowerStandbyEnabled() {
        return false;
    }

    /** What PowerManager.isInteractive and isScreenOn ask. */
    @Override
    public boolean isDisplayInteractive(int displayId) {
        return true;
    }

    @Override
    public boolean areAutoPowerSaveModesEnabled() {
        return false;
    }
}
