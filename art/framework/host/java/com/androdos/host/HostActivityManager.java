// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IActivityManager;
import android.app.IApplicationThread;
import android.os.Binder;
import android.os.IBinder;
import android.os.RemoteException;

/**
 * Host side of {@code IActivityManager}. It extends the AIDL-generated
 * {@code Default}, so only methods the app process actually calls are written.
 * The binder carries this object as its local interface, so the original
 * {@code IActivityManager.Stub.asInterface} and {@code ActivityManager.getService()}
 * return it without a transaction.
 *
 * <p>{@code attachApplication} and {@code finishAttachApplication} are the two
 * calls the original {@code ActivityThread} makes while it starts; they are
 * handed to {@link HostActivityLauncher}, which plays the system side.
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

    @Override
    public void attachApplication(IApplicationThread thread, long startSeq) throws RemoteException {
        HostLog.record("activity.attachApplication " + startSeq);
        HostActivityLauncher.attached(thread, startSeq);
    }

    @Override
    public void finishAttachApplication(long startSeq, long timestampApplicationOnCreateNs) {
        HostLog.record("activity.finishAttachApplication " + startSeq);
        HostActivityLauncher.applicationBound(startSeq);
    }
}
