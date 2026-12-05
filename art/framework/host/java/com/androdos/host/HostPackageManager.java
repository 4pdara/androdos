// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.ComponentName;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.IPackageManager;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.IBinder;

/**
 * Host side of {@code IPackageManager} ({@code package}) for the one installed
 * APK. Facts come from the original {@code PackageParser} reading the APK's
 * binary manifest ({@link HostActivityLauncher}). Other packages are unknown.
 *
 * <p>Permission checks answer {@code PERMISSION_DENIED}: the generated default
 * (0) would mean "granted" for everything. Runtime permissions are A3 work; the
 * Windows AppContainer stays the real boundary either way.
 */
final class HostPackageManager extends IPackageManager.Default {
    static final String DESCRIPTOR = "android.content.pm.IPackageManager";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final ApplicationInfo application;
    private final ActivityInfo activity;
    private final PackageInfo pkg;

    HostPackageManager(ApplicationInfo application, ActivityInfo activity, PackageInfo pkg) {
        this.application = application;
        this.activity = activity;
        this.pkg = pkg;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public ApplicationInfo getApplicationInfo(String packageName, long flags, int userId) {
        HostLog.record("package.getApplicationInfo " + packageName);
        return application.packageName.equals(packageName) ? new ApplicationInfo(application) : null;
    }

    @Override
    public ActivityInfo getActivityInfo(ComponentName component, long flags, int userId) {
        HostLog.record("package.getActivityInfo " + (component == null ? null : component.flattenToShortString()));
        if (component == null || !application.packageName.equals(component.getPackageName())
                || !activity.name.equals(component.getClassName())) {
            return null;
        }
        return new ActivityInfo(activity);
    }

    @Override
    public PackageInfo getPackageInfo(String packageName, long flags, int userId) {
        HostLog.record("package.getPackageInfo " + packageName);
        return application.packageName.equals(packageName) ? pkg : null;
    }

    @Override
    public int checkPermission(String permName, String pkgName, int userId) {
        HostLog.record("package.checkPermission " + permName);
        return PackageManager.PERMISSION_DENIED;
    }

    @Override
    public int checkUidPermission(String permName, int uid) {
        HostLog.record("package.checkUidPermission " + permName);
        return PackageManager.PERMISSION_DENIED;
    }
}
