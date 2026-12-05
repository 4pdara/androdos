// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IActivityManager;
import android.os.Binder;
import android.os.IBinder;

/**
 * Host side of {@code IActivityManager} (A1 step 3 fills in the launch calls).
 * It extends the AIDL-generated {@code Default}, so only methods the app process
 * actually calls are written. The binder carries this object as its local
 * interface, so the original {@code IActivityManager.Stub.asInterface} and
 * {@code ActivityManager.getService()} return it without a transaction.
 */
public final class HostActivityManager extends IActivityManager.Default {
    static final String DESCRIPTOR = "android.app.IActivityManager";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostActivityManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }
}
