// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.admin.IDevicePolicyManager;
import android.os.Binder;
import android.os.IBinder;

/**
 * Host side of {@code IDevicePolicyManager} ({@code device_policy}), which
 * {@link android.app.admin.DevicePolicyManager} needs (without it the manager
 * is null: Olauncher's home screen failed). AndroDos has no device owner,
 * profile owner or active device admin and enforces no policy, so every
 * query keeps the AIDL default (no admin, no restriction, nothing set); an
 * app that asks to become an admin is sent to an activity that does not exist
 * here, as on a device without the admin settings screen.
 */
final class HostDevicePolicyManager extends IDevicePolicyManager.Default {
    static final String DESCRIPTOR = "android.app.admin.IDevicePolicyManager";
    static final String SERVICE = "device_policy";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostDevicePolicyManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }
}
