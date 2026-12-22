// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.IBinder;
import android.os.IInterface;
import android.os.Parcel;
import android.os.RemoteException;
import java.io.FileDescriptor;

/**
 * An activity's token (HostTask), as the app has it from the system server: an
 * {@link IBinder} that is not a local {@link Binder}. ActivityThread does
 * nothing on {@code Activity.recreate()} when the token is a local Binder (an
 * activity the server does not know), so an app that changed its theme or
 * language stayed as it was.
 */
final class HostActivityToken implements IBinder {
    private final Binder server = new Binder();

    @Override
    public String getInterfaceDescriptor() {
        return server.getInterfaceDescriptor();
    }

    @Override
    public boolean pingBinder() {
        return true;
    }

    @Override
    public boolean isBinderAlive() {
        return true;
    }

    @Override
    public IInterface queryLocalInterface(String descriptor) {
        return null;
    }

    @Override
    public void dump(FileDescriptor fd, String[] args) {
    }

    @Override
    public void dumpAsync(FileDescriptor fd, String[] args) {
    }

    @Override
    public void shellCommand(FileDescriptor in, FileDescriptor out, FileDescriptor err, String[] args,
            android.os.ShellCallback shellCallback, android.os.ResultReceiver resultReceiver) {
        resultReceiver.send(-1, null);
    }

    @Override
    public boolean transact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
        return server.transact(code, data, reply, flags);
    }

    /** The token lives as long as the app: it never dies before its holder. */
    @Override
    public void linkToDeath(DeathRecipient recipient, int flags) {
    }

    @Override
    public boolean unlinkToDeath(DeathRecipient recipient, int flags) {
        return true;
    }
}
