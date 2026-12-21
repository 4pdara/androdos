// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IActivityClientController;
import android.content.ComponentName;
import android.content.Intent;
import android.content.res.Configuration;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.PersistableBundle;

/**
 * Receives the lifecycle reports the original {@code ActivityThread} sends after
 * each transaction ({@code activityResumed}, {@code activityPaused}, ...). On a
 * phone these go to {@code ActivityTaskManagerService}; here they drive
 * {@link HostActivityLauncher} to the next lifecycle step.
 */
final class HostActivityClientController extends IActivityClientController.Default {
    static final String DESCRIPTOR = "android.app.IActivityClientController";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostActivityClientController() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public void activityIdle(IBinder token, Configuration config, boolean stopProfiling) {
        HostLog.record("client.activityIdle");
        report("idle", token);
    }

    @Override
    public void activityResumed(IBinder token, boolean handleSplashScreenExit) {
        HostLog.record("client.activityResumed");
        report("resumed", token);
    }

    @Override
    public void activityTopResumedStateLost() {
        HostLog.record("client.activityTopResumedStateLost");
    }

    @Override
    public void activityPaused(IBinder token) {
        HostLog.record("client.activityPaused");
        report("paused", token);
    }

    @Override
    public void activityStopped(IBinder token, Bundle state, PersistableBundle persistentState,
            CharSequence description) {
        HostLog.record("client.activityStopped");
        report("stopped", token);
    }

    /** Activity.setTaskDescription: a label names the activity's window (HostWindowSession). */
    @Override
    public void setTaskDescription(IBinder token, android.app.ActivityManager.TaskDescription values) {
        HostLog.record("client.setTaskDescription");
        HostWindowSession.taskDescriptionChanged(token, values != null ? values.getLabel() : null);
    }

    @Override
    public void activityDestroyed(IBinder token) {
        HostLog.record("client.activityDestroyed");
        report("destroyed", token);
    }

    private static void report(String what, IBinder token) {
        if (HostActivityLauncher.interactive()) {
            HostTask.reported(what, token);
        } else {
            HostActivityLauncher.reported(what, token);
        }
    }

    // Product run only (HostTask); the fixture checks keep the AIDL defaults.
    @Override
    public boolean finishActivity(IBinder token, int code, Intent data, int finishTask) {
        return HostActivityLauncher.interactive() && HostTask.finish(token, code, data);
    }

    @Override
    public int getTaskForActivity(IBinder token, boolean onlyRoot) {
        return HostActivityLauncher.interactive() ? HostTask.taskFor(token, onlyRoot) : 0;
    }

    @Override
    public ComponentName getCallingActivity(IBinder token) {
        return HostActivityLauncher.interactive() ? HostTask.callingActivity(token) : null;
    }

    @Override
    public String getCallingPackage(IBinder token) {
        return HostActivityLauncher.interactive() ? HostTask.callingPackage(token) : null;
    }
}
