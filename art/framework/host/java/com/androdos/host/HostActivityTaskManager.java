// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityManager;
import android.app.IActivityClientController;
import android.app.IApplicationThread;
import android.app.ProfilerInfo;
import android.content.Intent;
import android.os.Bundle;
import android.app.IActivityTaskManager;
import android.os.Binder;
import android.os.IBinder;

/** Host side of {@code IActivityTaskManager} ({@code activity_task}). */
final class HostActivityTaskManager extends IActivityTaskManager.Default {
    static final String DESCRIPTOR = "android.app.IActivityTaskManager";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final HostActivityClientController client = new HostActivityClientController();

    HostActivityTaskManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public IActivityClientController getActivityClientController() {
        HostLog.record("activity_task.getActivityClientController");
        return client;
    }

    HostActivityClientController client() {
        return client;
    }

    @Override
    public int startActivity(IApplicationThread caller, String callingPackage, String callingFeatureId,
            Intent intent, String resolvedType, IBinder resultTo, String resultWho, int requestCode, int flags,
            ProfilerInfo profilerInfo, Bundle options) {
        if (!HostActivityLauncher.interactive()) {
            HostLog.record("activity_task.startActivity " + intent);
            return ActivityManager.START_INTENT_NOT_RESOLVED;
        }
        return HostTask.startActivity(intent, resolvedType, resultTo, resultWho, requestCode);
    }
}
