// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IActivityClientController;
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
        HostActivityLauncher.reported("idle", token);
    }

    @Override
    public void activityResumed(IBinder token, boolean handleSplashScreenExit) {
        HostLog.record("client.activityResumed");
        HostActivityLauncher.reported("resumed", token);
    }

    @Override
    public void activityTopResumedStateLost() {
        HostLog.record("client.activityTopResumedStateLost");
    }

    @Override
    public void activityPaused(IBinder token) {
        HostLog.record("client.activityPaused");
        HostActivityLauncher.reported("paused", token);
    }

    @Override
    public void activityStopped(IBinder token, Bundle state, PersistableBundle persistentState,
            CharSequence description) {
        HostLog.record("client.activityStopped");
        HostActivityLauncher.reported("stopped", token);
    }

    @Override
    public void activityDestroyed(IBinder token) {
        HostLog.record("client.activityDestroyed");
        HostActivityLauncher.reported("destroyed", token);
    }
}
