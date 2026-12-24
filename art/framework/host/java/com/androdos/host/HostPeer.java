// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ActivityThread;
import android.app.ContentProviderHolder;
import android.app.IServiceConnection;
import android.content.ComponentName;
import android.content.IContentProvider;
import android.content.IIntentReceiver;
import android.content.IIntentSender;
import android.content.Intent;
import android.content.pm.ComponentInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * What the activity manager does between two processes of the device
 * (art/framework/SYSTEM-APPS.md "Processes of their own"): this process's
 * entry object, and the requests to another's. On a device system_server
 * stands between them. Here each process is the authority for its own
 * packages: a request runs in the process that owns the component, and every
 * check is made there, against the UID the engine gave the call. What the
 * asking process checks before it asks only decides what it tells its app at
 * once.
 */
final class HostPeer extends Binder {
    private static final String DESCRIPTOR = "com.androdos.host.HostPeer";
    private static final int BIND = 1, UNBIND = 2, START = 3, STOP = 4, PROVIDER = 5, BROADCAST = 6, ACTIVITY = 7, SENDER = 8,
            ACCOUNTS = 9, STATES = 10, SENDER_INFO = 11;
    private static final HostPeer entry = new HostPeer();

    private HostPeer() {
        attachInterface(null, DESCRIPTOR);
    }

    /** Joins the processes of the device, when the engine connected this one. */
    static void connect() {
        HostRemote.connect(entry);
    }

    private static String where(int uid) {
        String[] names = HostActivityLauncher.packages().getPackagesForUid(uid);
        return names == null ? "uid " + uid : names[0];
    }

    // The requests, in the process that owns the component.

    @Override
    protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
        if (code < BIND || code > SENDER_INFO) {
            return super.onTransact(code, data, reply, flags);
        }
        data.enforceInterface(DESCRIPTOR);
        int uid = Binder.getCallingUid();
        // The host's own work, and what it calls, is this process's from here.
        long identity = Binder.clearCallingIdentity();
        try {
            switch (code) {
                case BIND: {
                    Intent intent = intent(data);
                    String type = data.readString();
                    IServiceConnection connection = IServiceConnection.Stub.asInterface(data.readStrongBinder());
                    HostServiceRecords.bindFor(uid, intent, type, connection, data.readLong());
                    return true;
                }
                case UNBIND:
                    HostServiceRecords.unbind(IServiceConnection.Stub.asInterface(data.readStrongBinder()));
                    return true;
                case START:
                    HostServiceRecords.startFor(uid, intent(data), data.readString());
                    return true;
                case STOP:
                    HostServiceRecords.stopFor(uid, intent(data), data.readString());
                    return true;
                case PROVIDER: {
                    IBinder provider = localProvider(data.readString(), uid);
                    reply.writeNoException();
                    reply.writeStrongBinder(provider);
                    return true;
                }
                case BROADCAST: {
                    Intent intent = intent(data);
                    String type = data.readString();
                    String[] permissions = data.createStringArray();
                    IIntentReceiver result = IIntentReceiver.Stub.asInterface(data.readStrongBinder());
                    HostBackground.received();
                    HostBroadcasts.deliverFor(uid, where(uid), intent, type, permissions, result, data.readInt(), data.readString(),
                            data.readBundle());
                    return true;
                }
                case ACTIVITY: {
                    Intent intent = intent(data);
                    String type = data.readString();
                    IBinder caller = data.readStrongBinder();
                    ComponentName from = data.readTypedObject(ComponentName.CREATOR);
                    int result = HostTask.startFor(uid, where(uid), intent, type, caller, from, client(data.readInt()));
                    if (result < 0) {
                        answer(caller, Activity.RESULT_CANCELED, null);
                    }
                    return true;
                }
                case SENDER: {
                    IBinder sender = data.readStrongBinder();
                    Intent fillIn = data.readInt() == 0 ? null : intent(data);
                    String type = data.readString();
                    IBinder caller = data.readStrongBinder();
                    HostBroadcasts.Sender found = HostBroadcasts.find(IIntentSender.Stub.asInterface(sender));
                    if (found == null || HostTask.startSender(found, fillIn, type, caller, client(data.readInt())) < 0) {
                        answer(caller, Activity.RESULT_CANCELED, null);
                    }
                    return true;
                }
                case ACCOUNTS:
                    reply.writeNoException();
                    reply.writeStrongBinder(HostAccounts.binder());
                    return true;
                case STATES: {
                    reply.writeNoException();
                    HostComponentStates states = HostActivityLauncher.packages().states();
                    reply.writeStringList(new ArrayList<>(states.getEnabledComponents()));
                    reply.writeStringList(new ArrayList<>(states.getDisabledComponents()));
                    return true;
                }
                default: {
                    HostBroadcasts.Sender found = HostBroadcasts.find(IIntentSender.Stub.asInterface(data.readStrongBinder()));
                    reply.writeNoException();
                    reply.writeInt(found == null ? -1 : found.type);
                    reply.writeInt(found != null && found.immutable() ? 1 : 0);
                    reply.writeString(found == null ? null : found.packageName);
                    return true;
                }
            }
        } finally {
            Binder.restoreCallingIdentity(identity);
        }
    }

    /**
     * The app's process whose task a screen belongs to: the one that asks, or
     * the one a system app's process asks for ({@code said}; 0: for itself).
     * 0 also outside a call, and in an app's process, whose screens are its own.
     */
    static int client(int said) {
        int process = HostRemote.callingProcess();
        if (process == 0 || HostRemote.user() == 0) {
            return 0;
        }
        HostRemote.Peer from = HostRemote.peer(process);
        return from == null || from.user == 0 ? process : said;
    }

    private static Intent intent(Parcel data) {
        Intent intent = Intent.CREATOR.createFromParcel(data);
        // What the sender gave is kept in its own process (HostUriGrants), where the provider asks.
        intent.removeFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
        return intent;
    }

    /** A provider of this process's packages, for {@code uid}: created and checked as {@link HostSystemApps#provider} does. */
    private static IBinder localProvider(String authority, int uid) {
        HostPackageManager packages = HostActivityLauncher.packages();
        ProviderInfo info = packages.resolveContentProvider(authority, 0, 0);
        if (info == null) {
            return null;
        }
        if (!HostActivityLauncher.packageName().equals(info.packageName)) {
            HostPackage other = HostPackageManager.other(info.packageName);
            if (other == null || other.remote() || other instanceof HostClients.Client) {
                return null;  // nobody asks this process for another's
            }
            ContentProviderHolder holder = HostSystemApps.provider(authority, uid);
            return holder == null ? null : holder.provider.asBinder();
        }
        HostSystemApps.checkProvider(info, authority, uid);
        IContentProvider provider = ActivityThread.currentActivityThread().acquireProvider(
                ActivityThread.currentApplication(), authority, 0, true);
        return provider == null ? null : provider.asBinder();
    }

    // The requests, from this process.

    /** The process, or the system user, that runs a package; 0 when none does and nothing starts one (an app). */
    private static int owner(HostPackage target) {
        if (target.remoteUser() != 0) {
            return target.remoteUser();
        }
        for (HostRemote.Peer peer : HostRemote.peers(true)) {
            if (peer.uid == target.uid) {
                return peer.process;
            }
        }
        return 0;
    }

    /** Whether a component's package is run by another process. */
    static HostPackage elsewhere(String packageName) {
        if (HostActivityLauncher.packageName().equals(packageName)) {
            return null;
        }
        HostPackage other = HostPackageManager.other(packageName);
        return other != null && (other.remote() || other instanceof HostClients.Client) ? other : null;
    }

    private static Parcel request() {
        Parcel data = Parcel.obtain();
        data.writeInterfaceToken(DESCRIPTOR);
        return data;
    }

    private static boolean send(int owner, int code, Parcel data, int options) {
        try {
            return owner != 0 && HostRemote.transact(owner, 0, code, data, null, IBinder.FLAG_ONEWAY, options);
        } catch (RemoteException e) {
            HostLog.record("peer.send " + code + " " + e);
            return false;
        } finally {
            data.recycle();
        }
    }

    static boolean bind(HostPackage target, Intent intent, String type, IServiceConnection connection, long flags) {
        HostUriGrants.give(intent, target.uid);
        Parcel data = request();
        intent.writeToParcel(data, 0);
        data.writeString(type);
        data.writeStrongBinder(connection.asBinder());
        data.writeLong(flags);
        return send(owner(target), BIND, data, 0);
    }

    static void unbind(HostPackage target, IServiceConnection connection) {
        Parcel data = request();
        data.writeStrongBinder(connection.asBinder());
        send(owner(target), UNBIND, data, HostRemote.ONLY_RUNNING);
    }

    static boolean service(HostPackage target, boolean start, Intent intent, String type) {
        if (start) {
            HostUriGrants.give(intent, target.uid);
        }
        Parcel data = request();
        intent.writeToParcel(data, 0);
        data.writeString(type);
        return send(owner(target), start ? START : STOP, data, start ? 0 : HostRemote.ONLY_RUNNING);
    }

    /** The provider of a package another process runs; null when that process does not start. */
    static ContentProviderHolder provider(HostPackage target, ProviderInfo info, String authority) {
        Parcel data = request();
        Parcel reply = Parcel.obtain();
        try {
            data.writeString(authority);
            int owner = owner(target);
            if (owner == 0 || !HostRemote.transact(owner, 0, PROVIDER, data, reply, 0, 0)) {
                return null;
            }
            reply.readException();
            IBinder provider = reply.readStrongBinder();
            if (provider == null) {
                return null;
            }
            ContentProviderHolder holder = new ContentProviderHolder(info);
            holder.provider = android.content.ContentProviderNative.asInterface(provider);
            holder.noReleaseNeeded = true;
            return holder;
        } catch (RemoteException e) {
            HostLog.record("peer.provider " + authority + " " + e);
            return null;
        } finally {
            data.recycle();
            reply.recycle();
        }
    }

    /** A broadcast for the receivers of other processes: those of one package, or registered ones in every running process. */
    static int broadcast(Intent intent, String type, String[] permissions, IIntentReceiver result, int code, String text, Bundle extras) {
        if (!HostRemote.available()) {
            return 0;
        }
        String to = intent.getComponent() != null ? intent.getComponent().getPackageName() : intent.getPackage();
        List<Integer> owners = new ArrayList<>();
        int options = 0;
        if (to != null) {
            HostPackage target = elsewhere(to);
            int owner = target == null ? 0 : owner(target);
            if (owner == 0) {
                return target != null && wakes(intent) && wake(target, broadcast(intent, type, permissions, result, code, text, extras, true)) ? 1 : 0;
            }
            owners.add(owner);
            HostUriGrants.give(intent, target.uid);
        } else {
            options = HostRemote.ONLY_RUNNING;
            for (HostRemote.Peer peer : HostRemote.peers(false)) {
                owners.add(peer.user);
            }
            for (HostRemote.Peer peer : HostRemote.peers(true)) {
                owners.add(peer.process);
            }
        }
        int sent = 0;
        for (int owner : owners) {
            sent += send(owner, BROADCAST, broadcast(intent, type, permissions, result, code, text, extras, to != null), options) ? 1 : 0;
        }
        return sent;
    }

    private static Parcel broadcast(Intent intent, String type, String[] permissions, IIntentReceiver result, int code, String text,
            Bundle extras, boolean answers) {
        Parcel data = request();
        intent.writeToParcel(data, 0);
        data.writeString(type);
        data.writeStringArray(permissions);
        data.writeStrongBinder(!answers || result == null ? null : result.asBinder());
        data.writeInt(code);
        data.writeString(text);
        data.writeBundle(extras);
        return data;
    }

    // A message pushed to an app that does not run (SYSTEM-APPS.md "Apps that wake others"): the engine starts it without
    // a window, where the user chose so, and the message waits here until its process comes.

    /** The one broadcast that starts an app: a message from Google's push service, which a phone delivers to a closed app too. */
    private static final String PUSHED = "com.google.android.c2dm.intent.RECEIVE";
    private static final long KEPT_NANOS = 300_000_000_000L;
    private static final int MOST_KEPT = 50;

    private static final class Kept {
        final Parcel data;
        final long at = System.nanoTime();

        Kept(Parcel data) {
            this.data = data;
        }
    }

    private static final Map<Integer, java.util.ArrayDeque<Kept>> waking = new HashMap<>();

    private static boolean wakes(Intent intent) {
        return HostRemote.user() != 0 && PUSHED.equals(intent.getAction());
    }

    private static boolean wake(final HostPackage target, Parcel data) {
        final int uid = target.uid;
        boolean asks;
        synchronized (waking) {
            java.util.ArrayDeque<Kept> kept = waking.get(uid);
            asks = kept == null;
            if (asks) {
                kept = new java.util.ArrayDeque<>();
                waking.put(uid, kept);
            }
            if (kept.size() >= MOST_KEPT) {
                kept.removeFirst().data.recycle();
            }
            kept.addLast(new Kept(data));
        }
        if (asks) {
            Thread thread = new Thread(new Runnable() {
                @Override public void run() {
                    String answer = HostRemote.ask("wake " + uid);
                    System.err.println("ANDRODOS_WAKE uid=" + uid + " " + answer);
                    for (HostRemote.Peer peer : HostRemote.peers(true)) {
                        arrived(peer);  // it came before its message was kept
                    }
                    if ("started".equals(answer) || "runs".equals(answer)) {
                        for (int i = 0; i < 60 && waits(uid); i++) {
                            android.os.SystemClock.sleep(500);  // the hub says next that it is there
                        }
                    }
                    drop(uid);
                }
            }, "AndroDos wake");
            thread.setDaemon(true);
            thread.start();
        }
        return true;
    }

    private static boolean waits(int uid) {
        synchronized (waking) {
            return waking.containsKey(uid);
        }
    }

    private static void drop(int uid) {
        synchronized (waking) {
            java.util.ArrayDeque<Kept> kept = waking.remove(uid);
            while (kept != null && !kept.isEmpty()) {
                kept.removeFirst().data.recycle();
            }
        }
    }

    /** Another process of the device is there: it gets what waited for it. */
    static void arrived(final HostRemote.Peer peer) {
        final java.util.ArrayDeque<Kept> kept;
        synchronized (waking) {
            kept = peer.user != 0 ? null : waking.remove(peer.uid);
        }
        if (kept == null) {
            return;
        }
        Thread thread = new Thread(new Runnable() {  // the caller reads what the hub sends
            @Override public void run() {
                while (!kept.isEmpty()) {
                    Kept next = kept.removeFirst();
                    if (System.nanoTime() - next.at > KEPT_NANOS) {
                        next.data.recycle();
                    } else {
                        send(peer.process, BROADCAST, next.data, 0);
                    }
                }
            }
        }, "AndroDos wake delivery");
        thread.setDaemon(true);
        thread.start();
    }

    /**
     * Starts an activity another process runs; {@code caller} hears its result
     * ({@link Result}). {@code client}: the app's process whose task it is in,
     * when a system app's screen starts it; else 0.
     */
    static boolean activity(HostPackage target, Intent intent, String type, IBinder caller, ComponentName from, int client) {
        HostUriGrants.give(intent, target.uid);
        Parcel data = request();
        intent.writeToParcel(data, 0);
        data.writeString(type);
        data.writeStrongBinder(caller);
        data.writeTypedObject(from, 0);
        data.writeInt(client);
        HostDesktop.allowForeground();
        return send(owner(target), ACTIVITY, data, 0);
    }

    /** Starts the activity of a PendingIntent another process made, as that process; {@code client} as for {@link #activity}. */
    static boolean sender(IIntentSender sender, Intent fillIn, String type, IBinder caller, int client) {
        if (!(sender.asBinder() instanceof HostRemoteBinder)) {
            return false;
        }
        Parcel data = request();
        data.writeStrongBinder(sender.asBinder());
        data.writeInt(fillIn == null ? 0 : 1);
        if (fillIn != null) {
            fillIn.writeToParcel(data, 0);
        }
        data.writeString(type);
        data.writeStrongBinder(caller);
        data.writeInt(client);
        HostDesktop.allowForeground();
        return send(((HostRemoteBinder) sender.asBinder()).owner, SENDER, data, 0);
    }

    /** What another process's PendingIntent is; its creator is a package of the UID the engine gave that process. Or null. */
    static ActivityManager.PendingIntentInfo senderInfo(IIntentSender sender) {
        HostRemote.Peer maker = maker(sender.asBinder());
        String[] names = maker == null ? null : HostActivityLauncher.packages().getPackagesForUid(maker.uid);
        if (names == null) {
            return null;
        }
        Parcel data = request();
        Parcel reply = Parcel.obtain();
        try {
            data.writeStrongBinder(sender.asBinder());
            HostRemote.transact(((HostRemoteBinder) sender.asBinder()).owner, 0, SENDER_INFO, data, reply, 0, 0);
            reply.readException();
            int type = reply.readInt();
            boolean immutable = reply.readInt() != 0;
            String said = reply.readString();
            return type < 0 ? null : new ActivityManager.PendingIntentInfo(java.util.Arrays.asList(names).contains(said) ? said : names[0],
                    maker.uid, immutable, type);
        } catch (RemoteException e) {
            return null;
        } finally {
            data.recycle();
            reply.recycle();
        }
    }

    /** The account service of a system user's process; null when it does not start. */
    static IBinder accounts(HostPackage target) {
        Parcel data = request();
        Parcel reply = Parcel.obtain();
        try {
            if (!HostRemote.transact(owner(target), 0, ACCOUNTS, data, reply, 0, 0)) {
                return null;
            }
            reply.readException();
            return reply.readStrongBinder();
        } catch (RemoteException e) {
            HostLog.record("peer.accounts " + e);
            return null;
        } finally {
            data.recycle();
            reply.recycle();
        }
    }

    // The component states another process keeps: asked again after a while, never by starting it.

    private static final long STATES_FRESH_NANOS = 2_000_000_000L;

    private static final class States {
        List<String> enabled = new ArrayList<>();
        List<String> disabled = new ArrayList<>();
        long at;
    }

    private static final Map<Integer, States> known = new HashMap<>();

    static boolean enabled(HostPackage target, ComponentInfo info) {
        int user = target.remoteUser();
        States states;
        synchronized (known) {
            states = known.get(user);
            if (states == null) {
                states = new States();
                states.at = System.nanoTime() - STATES_FRESH_NANOS;
                known.put(user, states);
            }
            if (System.nanoTime() - states.at < STATES_FRESH_NANOS || HostRemote.processOf(user) == 0) {
                return states.enabled.contains(info.name) || info.enabled && !states.disabled.contains(info.name);
            }
            states.at = System.nanoTime();  // one asks; the others use the last answer meanwhile
        }
        Parcel data = request();
        Parcel reply = Parcel.obtain();
        try {
            if (HostRemote.transact(user, 0, STATES, data, reply, 0, HostRemote.ONLY_RUNNING)) {
                reply.readException();
                List<String> enabled = reply.createStringArrayList(), disabled = reply.createStringArrayList();
                synchronized (known) {
                    states.enabled = enabled;
                    states.disabled = disabled;
                }
            }
        } catch (RemoteException e) {
            HostLog.record("peer.states " + e);
        } finally {
            data.recycle();
            reply.recycle();
        }
        synchronized (known) {
            return states.enabled.contains(info.name) || info.enabled && !states.disabled.contains(info.name);
        }
    }

    /** Hears the result of an activity in another process. */
    abstract static class Result extends Binder {
        private static final int RESULT = 1;
        private static final String DESCRIPTOR = "com.androdos.host.HostPeer.Result";
        private boolean answered;

        abstract void result(int code, Intent data);

        /** Once, whoever says it first (the activity, or the end of its process). */
        final void once(int code, Intent data) {
            synchronized (this) {
                if (answered) {
                    return;
                }
                answered = true;
            }
            synchronized (results) {
                results.remove(this);
            }
            result(code, data);
        }

        @Override
        protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
            if (code != RESULT) {
                return super.onTransact(code, data, reply, flags);
            }
            data.enforceInterface(DESCRIPTOR);
            int result = data.readInt();
            Intent intent = data.readInt() == 0 ? null : HostPeer.intent(data);
            once(result, intent);
            return true;
        }
    }

    private static final Map<Result, Integer> results = new HashMap<>();

    /** Waits for the answer of a system user's process (or of {@code process}); its end cancels. */
    static void expect(Result result, int userOrProcess) {
        synchronized (results) {
            results.put(result, userOrProcess);
        }
    }

    static int ownerOf(HostPackage target) {
        return owner(target);
    }

    /** The result of an activity here, for the process that started it. */
    static void answer(IBinder caller, int code, Intent intent) {
        if (caller == null) {
            return;
        }
        if (caller instanceof Result) {
            ((Result) caller).once(code, intent);  // came back to this process
            return;
        }
        HostRemote.Peer waits = maker(caller);
        if (waits != null) {
            HostUriGrants.give(intent, waits.uid);
        }
        Parcel data = Parcel.obtain();
        try {
            data.writeInterfaceToken(Result.DESCRIPTOR);
            data.writeInt(code);
            data.writeInt(intent == null ? 0 : 1);
            if (intent != null) {
                intent.writeToParcel(data, 0);
            }
            caller.transact(Result.RESULT, data, null, IBinder.FLAG_ONEWAY);
        } catch (RemoteException e) {
            HostLog.record("peer.result " + e);
        } finally {
            data.recycle();
        }
    }

    /** Another process ended. */
    static void gone(HostRemote.Peer peer) {
        HostLog.record("peer.gone " + peer.name);
        HostUriGrants.gone(peer.uid);
        List<Result> waiting = new ArrayList<>();
        synchronized (results) {
            for (Map.Entry<Result, Integer> e : results.entrySet()) {
                if (e.getValue() == peer.process || peer.user != 0 && e.getValue() == peer.user) {
                    waiting.add(e.getKey());
                }
            }
        }
        for (Result result : waiting) {
            result.once(Activity.RESULT_CANCELED, null);
        }
        if (peer.user != 0) {
            HostServiceRecords.gone(peer.user);
        } else {
            HostTask.gone(peer.process);
        }
    }

    /** The package of the process that made an object, as the engine knows it; null for this process's own. */
    static HostRemote.Peer maker(IBinder object) {
        return object instanceof HostRemoteBinder ? HostRemote.peer(((HostRemoteBinder) object).owner) : null;
    }
}
