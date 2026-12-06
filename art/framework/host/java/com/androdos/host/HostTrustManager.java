// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.trust.ITrustManager;
import android.os.Binder;
import android.os.IBinder;

/**
 * Host side of {@code ITrustManager} ({@code trust}), which KeyguardManager
 * needs. AndroDos has no Android lock screen: the Windows session is the
 * lock, so the device is neither secure nor locked for the app (the AIDL
 * defaults, recorded when asked). No trust agents exist.
 */
final class HostTrustManager extends ITrustManager.Default {
    static final String DESCRIPTOR = "android.app.trust.ITrustManager";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostTrustManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public boolean isDeviceSecure(int userId, int deviceId) {
        HostLog.record("trust.isDeviceSecure " + userId);
        return false;
    }

    @Override
    public boolean isDeviceLocked(int userId, int deviceId) {
        HostLog.record("trust.isDeviceLocked " + userId);
        return false;
    }
}
