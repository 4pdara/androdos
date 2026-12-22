// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.DeadObjectException;
import android.os.IBinder;
import android.os.IInterface;
import android.os.Parcel;
import android.os.RemoteException;
import android.os.ResultReceiver;
import android.os.ShellCallback;

import java.io.FileDescriptor;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** An object of another process, as {@code BinderProxy} is one on a device ({@link HostRemote}). */
final class HostRemoteBinder implements IBinder {
    /** Those that somebody links to: kept while their process lives. */
    private static final Set<HostRemoteBinder> linked = new HashSet<>();
    final int owner;
    final long id;
    private final List<DeathRecipient> recipients = new ArrayList<>();
    private boolean dead;
    private String descriptor;

    HostRemoteBinder(int owner, long id) {
        this.owner = owner;
        this.id = id;
    }

    @Override
    public String getInterfaceDescriptor() throws RemoteException {
        synchronized (this) {
            if (descriptor != null) {
                return descriptor;
            }
        }
        Parcel data = Parcel.obtain();
        Parcel reply = Parcel.obtain();
        try {
            transact(INTERFACE_TRANSACTION, data, reply, 0);
            String text = reply.readString();
            synchronized (this) {
                descriptor = text;
            }
            return text;
        } finally {
            data.recycle();
            reply.recycle();
        }
    }

    @Override
    public boolean pingBinder() {
        Parcel data = Parcel.obtain();
        Parcel reply = Parcel.obtain();
        try {
            return transact(PING_TRANSACTION, data, reply, 0);
        } catch (RemoteException e) {
            return false;
        } finally {
            data.recycle();
            reply.recycle();
        }
    }

    @Override
    public synchronized boolean isBinderAlive() {
        return !dead;
    }

    @Override
    public IInterface queryLocalInterface(String name) {
        return null;
    }

    /** No descriptor crosses processes here, so nothing is dumped. */
    @Override
    public void dump(FileDescriptor fd, String[] args) {}

    @Override
    public void dumpAsync(FileDescriptor fd, String[] args) {}

    @Override
    public void shellCommand(FileDescriptor in, FileDescriptor out, FileDescriptor err, String[] args, ShellCallback callback,
            ResultReceiver result) {
        result.send(-1, null);
    }

    @Override
    public boolean transact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
        if (!isBinderAlive()) {
            throw new DeadObjectException();
        }
        return HostRemote.transact(owner, id, code, data, reply, flags, 0);
    }

    @Override
    public void linkToDeath(DeathRecipient recipient, int flags) throws RemoteException {
        synchronized (this) {
            if (dead) {
                throw new DeadObjectException();
            }
            recipients.add(recipient);
        }
        synchronized (linked) {
            linked.add(this);
        }
    }

    @Override
    public boolean unlinkToDeath(DeathRecipient recipient, int flags) {
        boolean last;
        synchronized (this) {
            if (dead) {
                return false;
            }
            if (!recipients.remove(recipient)) {
                throw new java.util.NoSuchElementException("Death link does not exist");
            }
            last = recipients.isEmpty();
        }
        if (last) {
            synchronized (linked) {
                linked.remove(this);
            }
        }
        return true;
    }

    /** Its process ended. */
    void died() {
        List<DeathRecipient> told;
        synchronized (this) {
            if (dead) {
                return;
            }
            dead = true;
            told = new ArrayList<>(recipients);
            recipients.clear();
        }
        synchronized (linked) {
            linked.remove(this);
        }
        for (DeathRecipient recipient : told) {
            try {
                recipient.binderDied(this);
            } catch (RuntimeException e) {
                HostLog.record("remote.binderDied " + e);
            }
        }
    }
}
