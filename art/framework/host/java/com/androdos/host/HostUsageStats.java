// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.PendingIntent;
import android.app.usage.IUsageStatsManager;
import android.app.usage.UsageStatsManager;
import android.os.Binder;
import android.os.IBinder;

/**
 * Host side of {@code IUsageStatsManager} ({@code usagestats}). As
 * UsageStatsService answers an app without PACKAGE_USAGE_STATS: every query
 * gives nothing (null, which UsageStatsManager turns into an empty result),
 * the app itself is active, and what needs a permission is refused.
 */
final class HostUsageStats extends IUsageStatsManager.Default {
    static final String DESCRIPTOR = "android.app.usage.IUsageStatsManager";
    static final String SERVICE = "usagestats";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final String packageName;

    HostUsageStats(String packageName) {
        this.packageName = packageName;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static SecurityException denied(String what, String permission) {
        return new SecurityException(what + ": Neither user " + Binder.getCallingUid() + " nor current process has " + permission + ".");
    }

    @Override
    public boolean isAppStandbyEnabled() {
        return true;
    }

    @Override
    public boolean isAppInactive(String of, int user, String caller) {
        return false;
    }

    private int bucket(String of) {
        if (!packageName.equals(of)) {
            throw denied("getAppStandbyBucket", "android.permission.PACKAGE_USAGE_STATS");
        }
        return UsageStatsManager.STANDBY_BUCKET_ACTIVE;
    }

    @Override
    public int getAppStandbyBucket(String of, String caller, int user) {
        return bucket(of);
    }

    @Override
    public int getAppMinStandbyBucket(String of, String caller, int user) {
        return bucket(of);
    }

    @Override
    public void setAppInactive(String of, boolean idle, int user) {
        throw denied("setAppInactive", "android.permission.CHANGE_APP_IDLE_STATE");
    }

    @Override
    public void setAppStandbyBucket(String of, int bucket, int user) {
        throw denied("setAppStandbyBucket", "android.permission.CHANGE_APP_IDLE_STATE");
    }

    @Override
    public int getUsageSource() {
        return UsageStatsManager.USAGE_SOURCE_TASK_ROOT_ACTIVITY;
    }

    @Override
    public void registerAppUsageObserver(int id, String[] packages, long timeLimit, PendingIntent intent, String caller) {
        throw denied("registerAppUsageObserver", "android.permission.OBSERVE_APP_USAGE");
    }

    @Override
    public void registerUsageSessionObserver(int id, String[] observed, long timeLimit, long sessionThreshold,
            PendingIntent limitReached, PendingIntent sessionEnd, String caller) {
        throw denied("registerUsageSessionObserver", "android.permission.OBSERVE_APP_USAGE");
    }

    @Override
    public void registerAppUsageLimitObserver(int id, String[] packages, long timeLimit, long timeUsed, PendingIntent intent, String caller) {
        throw denied("registerAppUsageLimitObserver", "android.permission.OBSERVE_APP_USAGE");
    }
}
