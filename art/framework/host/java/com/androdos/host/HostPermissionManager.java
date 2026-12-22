// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.content.pm.permission.SplitPermissionInfoParcelable;
import android.os.Binder;
import android.os.IBinder;
import android.permission.IPermissionManager;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/**
 * Host side of {@code IPermissionManager} ({@code permissionmgr}). The original
 * {@code PackageParser} asks it for split permissions (permissions a platform
 * release split out of older ones, granted to apps targeting earlier SDKs).
 * Of the platform's list (data/etc/platform.xml) only the two entries about
 * permissions {@link HostPermissions} grants are given: an app that requests
 * precise location or writing the storage requests the lesser one with it.
 */
final class HostPermissionManager extends IPermissionManager.Default {
    static final String DESCRIPTOR = "android.permission.IPermissionManager";
    /** The parser's targetSdk of an entry without one (VMRuntime.SDK_VERSION_CUR_DEVELOPMENT + 1). */
    private static final int EVERY_TARGET = 10001;
    private final Binder binder = new Binder(DESCRIPTOR);

    HostPermissionManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public List<SplitPermissionInfoParcelable> getSplitPermissions() {
        HostLog.record("permissionmgr.getSplitPermissions");
        return Arrays.asList(
                new SplitPermissionInfoParcelable(Manifest.permission.ACCESS_FINE_LOCATION,
                        Collections.singletonList(Manifest.permission.ACCESS_COARSE_LOCATION), EVERY_TARGET),
                new SplitPermissionInfoParcelable(Manifest.permission.WRITE_EXTERNAL_STORAGE,
                        Collections.singletonList(Manifest.permission.READ_EXTERNAL_STORAGE), EVERY_TARGET));
    }

    @Override
    public int checkPermission(String packageName, String permissionName, String persistentDeviceId, int userId) {
        return HostPermissions.checkPackage(packageName, permissionName);
    }

    @Override
    public int checkUidPermission(int uid, String permissionName, int deviceId) {
        return HostPermissions.check(permissionName, uid);
    }

    /** True once the user closed the question without deciding; a kept No is final, as on Android. */
    @Override
    public boolean shouldShowRequestPermissionRationale(String packageName, String permissionName, int deviceId, int userId) {
        if (HostPermissions.notifications(permissionName, android.os.Process.myUid())) {
            return HostNotifications.undecided();
        }
        String device = HostPermissions.device(permissionName, android.os.Process.myUid());
        return device != null && !HostPermissions.beforeRuntimePermissions() && HostDeviceAccess.undecided(device);
    }

    @Override
    public int getPermissionRequestState(String packageName, String permissionName, int deviceId) {
        if (HostPermissions.checkPackage(packageName, permissionName) == PackageManager.PERMISSION_GRANTED) {
            return Context.PERMISSION_REQUEST_STATE_GRANTED;
        }
        if (HostPermissions.notifications(permissionName, android.os.Process.myUid()) && HostNotifications.unasked()) {
            return Context.PERMISSION_REQUEST_STATE_REQUESTABLE;
        }
        String device = HostPermissions.device(permissionName, android.os.Process.myUid());
        return device != null && HostDeviceAccess.UNASKED.equals(HostDeviceAccess.check(device))
                ? Context.PERMISSION_REQUEST_STATE_REQUESTABLE : Context.PERMISSION_REQUEST_STATE_UNREQUESTABLE;
    }
}
