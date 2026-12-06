// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.permission.SplitPermissionInfoParcelable;
import android.os.Binder;
import android.os.IBinder;
import android.permission.IPermissionManager;

import java.util.Collections;
import java.util.List;

/**
 * Host side of {@code IPermissionManager} ({@code permissionmgr}). The original
 * {@code PackageParser} asks it for split permissions (permissions a platform
 * release split out of older ones, granted to apps targeting earlier SDKs).
 * AndroDos grants no permissions yet (A3), so there is nothing to split; the
 * list is empty rather than guessed.
 */
final class HostPermissionManager extends IPermissionManager.Default {
    static final String DESCRIPTOR = "android.permission.IPermissionManager";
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
        return Collections.emptyList();
    }

    @Override
    public int checkPermission(String packageName, String permissionName, String persistentDeviceId, int userId) {
        return HostPermissions.checkPackage(packageName, permissionName);
    }

    @Override
    public int checkUidPermission(int uid, String permissionName, int deviceId) {
        return HostPermissions.check(permissionName, uid);
    }
}
