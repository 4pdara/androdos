// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IActivityClientController;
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
}
