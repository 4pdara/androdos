// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityManager;
import android.app.IApplicationThread;
import android.app.IServiceConnection;
import android.app.Notification;
import android.app.Service;
import android.app.ServiceStartArgs;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ParceledListSlice;
import android.content.pm.ResolveInfo;
import android.content.pm.ServiceInfo;
import android.content.res.CompatibilityInfo;
import android.os.Binder;
import android.os.IBinder;
import android.os.Process;
import android.os.RemoteException;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * The app's own services (started and bound), as the activity manager runs
 * them for one app: the original ActivityThread creates the service
 * ({@code scheduleCreateService}), delivers start requests
 * ({@code scheduleServiceArgs}), binds ({@code scheduleBindService}, the
 * service publishes its binder, each connection gets
 * {@code IServiceConnection.connected}), unbinds and destroys it
 * ({@code scheduleStopService}) once it is neither started nor bound.
 *
 * <p>Services declared in the app's own manifest are reachable, and the
 * exported services of system apps ({@link HostSystemApps},
 * art/framework/SYSTEM-APPS.md): the original ActivityThread creates those
 * from the system app's own LoadedApk and Application in this process, and
 * the binder they publish reaches the app through the same connection path.
 * As ActiveServices checks a caller from another package, such a service
 * must be exported and the caller must hold its permission
 * ({@code android:permission}); otherwise the bind fails (-1: the app's
 * ContextImpl throws "Not allowed to bind to service") and a start returns
 * "!" with the reason. Other packages' services do not exist here.
 *
 * <p>A service whose package runs in another process
 * (art/framework/SYSTEM-APPS.md "Processes of their own") is bound and
 * started there: {@link HostPeer} asks that process, which keeps the record
 * and makes the same checks against the caller the engine names
 * ({@link #bindFor}, {@link #startFor}).
 *
 * Foreground services are recorded
 * (their notification goes through the notification service); the app
 * process lives while its window is open, so a service outlives neither.
 */
final class HostServiceRecords {
    private static final Object LOCK = new Object();

    private static final class Connection {
        final IServiceConnection connection;
        final Intent intent;
        final long flags;
        Binding binding;

        Connection(IServiceConnection connection, Intent intent, long flags) {
            this.connection = connection;
            this.intent = intent;
            this.flags = flags;
        }
    }

    /**
     * One onBind of a service (IntentBindRecord): the service is asked once
     * for each distinct intent (Intent.FilterComparison), so a media app's
     * MediaBrowserService action and its own binder stay apart.
     */
    private static final class Binding {
        final Intent.FilterComparison filter;
        final Intent intent;
        IBinder published;
        boolean requested;  // onBind was asked for
        boolean received;   // and answered, maybe with null
        boolean bound;      // the service has it bound now
        boolean rebind;     // onUnbind asked for onRebind

        Binding(Intent intent) {
            this.intent = new Intent(intent);
            this.filter = new Intent.FilterComparison(this.intent);
        }
    }

    private static final class Record {
        final IBinder token = new Binder();
        final ServiceInfo info;
        final ComponentName name;
        boolean created;
        boolean started;
        int lastStartId;
        final List<Binding> bindings = new ArrayList<>();
        boolean foreground;
        final long since = android.os.SystemClock.elapsedRealtime();
        int notification;  // the one it shows while it runs in the foreground, or 0
        final List<Connection> connections = new ArrayList<>();

        Record(ServiceInfo info) {
            this.info = info;
            this.name = new ComponentName(info.packageName, info.name);
        }

        Binding binding(Intent intent) {
            Intent.FilterComparison filter = new Intent.FilterComparison(intent);
            for (Binding b : bindings) {
                if (b.filter.equals(filter)) {
                    return b;
                }
            }
            return null;
        }

        void connect(Connection connection) {
            Binding b = binding(connection.intent);
            if (b == null) {
                b = new Binding(connection.intent);
                bindings.add(b);
            }
            connection.binding = b;
            connections.add(connection);
        }

        boolean used(Binding b) {
            for (Connection c : connections) {
                if (c.binding == b) {
                    return true;
                }
            }
            return false;
        }
    }

    /** ActiveServices.requestServiceBindingLocked (under LOCK). */
    private static void request(Record r, Binding b, boolean rebind) throws RemoteException {
        b.requested = true;
        b.bound = true;
        b.rebind = false;
        HostActivityLauncher.applicationThread().scheduleBindService(r.token, new Intent(b.intent), rebind,
                ActivityManager.PROCESS_STATE_SERVICE, 0);
        HostLog.record("service." + (rebind ? "rebind " : "bind ") + r.name.getShortClassName());
    }

    private static final List<Record> records = new ArrayList<>();

    /** A bind this process asked another for. */
    private static final class Elsewhere {
        final HostPackage target;
        final Connection connection;
        final String type;

        Elsewhere(HostPackage target, Connection connection, String type) {
            this.target = target;
            this.connection = connection;
            this.type = type;
        }
    }

    private static final List<Elsewhere> elsewhere = new ArrayList<>();

    private HostServiceRecords() {}

    private static ServiceInfo resolve(Intent service, String resolvedType) {
        HostPackageManager packages = HostActivityLauncher.packages();
        if (packages == null || service == null) {
            return null;
        }
        ResolveInfo resolved = packages.resolveService(service, resolvedType, 0, 0);
        return resolved == null ? null : resolved.serviceInfo;
    }

    private static Record find(ComponentName name) {
        for (Record r : records) {
            if (r.name.equals(name)) {
                return r;
            }
        }
        return null;
    }

    private static Record find(IBinder token) {
        for (Record r : records) {
            if (r.token == token) {
                return r;
            }
        }
        return null;
    }

    /**
     * ActiveServices.retrieveServiceLocked's checks for a caller from another
     * package: null when allowed, else why not (logged as a permission denial).
     */
    private static String denied(ServiceInfo info, int caller) {
        if (caller == Process.myUid() && HostSystemApps.find(info.packageName) == null && HostPeer.elsewhere(info.packageName) == null
                || caller == info.applicationInfo.uid) {
            return null;  // the app's own service, or one of the same Android user
        }
        String reason = null;
        if (!info.exported) {
            reason = "not exported from uid " + info.applicationInfo.uid;
        } else if (info.permission != null && !HostPermissions.holds(info.permission, caller)) {
            reason = info.permission;
        }
        if (reason != null) {
            System.err.println("ANDRODOS_SYSTEM_SERVICE_DENIED service=" + info.packageName + "/" + info.name + " requires=" + reason);
            System.err.flush();
            HostLog.record("service.denied " + info.name);
        }
        return reason;
    }

    /** Creates the service in the app's process if it is not there yet. */
    private static Record ensure(ServiceInfo info) throws RemoteException {
        Record r = find(new ComponentName(info.packageName, info.name));
        if (r != null && r.created) {
            return r;
        }
        if (r == null) {
            r = new Record(info);
            records.add(r);
        }
        IApplicationThread thread = HostActivityLauncher.applicationThread();
        if (thread == null) {
            throw new RemoteException("No application thread");
        }
        thread.scheduleCreateService(r.token, HostTextToSpeech.hosted(info), CompatibilityInfo.DEFAULT_COMPATIBILITY_INFO,
                ActivityManager.PROCESS_STATE_SERVICE);
        if (HostSystemApps.find(info.packageName) != null) {
            HostSystemApps.keepContextClassLoader();
        }
        r.created = true;
        HostLog.record("service.create " + r.name.getShortClassName());
        return r;
    }

    static ComponentName start(Intent service, String resolvedType) {
        return startFor(Process.myUid(), service, resolvedType);
    }

    /** For {@code caller}: this process, or the one that asked. */
    static ComponentName startFor(int caller, Intent service, String resolvedType) {
        ServiceInfo info = resolve(service, resolvedType);
        if (info == null) {
            HostLog.record("service.start unresolved " + service);
            return null;
        }
        String denial = denied(info, caller);
        if (denial != null) {
            return new ComponentName("!", denial);
        }
        HostPackage other = HostPeer.elsewhere(info.packageName);
        if (other != null) {
            ComponentName name = new ComponentName(info.packageName, info.name);
            HostLog.record("service.start elsewhere " + name.flattenToShortString());
            return caller == Process.myUid() && HostPeer.service(other, true, new Intent(service).setComponent(name), resolvedType) ? name : null;
        }
        try {
            Record r;
            int startId;
            synchronized (LOCK) {
                r = ensure(info);
                r.started = true;
                startId = ++r.lastStartId;
            }
            synchronized (LOCK) {
                // Connections that waited for the service (bound without
                // BIND_AUTO_CREATE) are bound now that it exists.
                for (Binding b : r.bindings) {
                    if (!b.requested && r.used(b)) {
                        request(r, b, false);
                    }
                }
            }
            List<ServiceStartArgs> args = new ArrayList<>();
            args.add(new ServiceStartArgs(false, startId, 0, new Intent(service)));
            HostActivityLauncher.applicationThread().scheduleServiceArgs(r.token, new ParceledListSlice<>(args));
            HostLog.record("service.start " + r.name.getShortClassName() + " id=" + startId);
            return r.name;
        } catch (RemoteException e) {
            HostLog.record("service.start " + e);
            return null;
        }
    }

    /** Destroys a service that is neither started nor bound. */
    private static void destroyIfIdle(Record r) throws RemoteException {
        if (r.started || !r.connections.isEmpty() || !r.created) {
            return;
        }
        r.created = false;
        records.remove(r);
        HostActivityLauncher.applicationThread().scheduleStopService(r.token);
        if (r.notification != 0) {
            HostNotifications.cancel(null, r.notification, true);
        }
        HostLog.record("service.destroy " + r.name.getShortClassName());
    }

    static int stop(Intent service, String resolvedType) {
        return stopFor(Process.myUid(), service, resolvedType);
    }

    static int stopFor(int caller, Intent service, String resolvedType) {
        ServiceInfo info = resolve(service, resolvedType);
        if (info == null || caller != Process.myUid() && denied(info, caller) != null) {
            return 0;
        }
        HostPackage other = HostPeer.elsewhere(info.packageName);
        if (other != null) {
            return caller == Process.myUid() && HostPeer.service(other, false,
                    new Intent(service).setComponent(new ComponentName(info.packageName, info.name)), resolvedType) ? 1 : 0;
        }
        synchronized (LOCK) {
            Record r = find(new ComponentName(info.packageName, info.name));
            if (r == null || !r.started) {
                return 0;
            }
            r.started = false;
            try {
                destroyIfIdle(r);
            } catch (RemoteException e) {
                HostLog.record("service.stop " + e);
            }
            return 1;
        }
    }

    /** stopSelf(startId): only when startId is the latest start request. */
    static boolean stopToken(ComponentName name, IBinder token, int startId) {
        synchronized (LOCK) {
            Record r = find(token);
            if (r == null || !r.started || (startId >= 0 && startId != r.lastStartId)) {
                return false;
            }
            r.started = false;
            try {
                destroyIfIdle(r);
            } catch (RemoteException e) {
                HostLog.record("service.stopSelf " + e);
            }
            return true;
        }
    }

    static int bind(Intent service, String resolvedType, IServiceConnection connection, long flags) {
        return bindFor(Process.myUid(), service, resolvedType, connection, flags);
    }

    /** For {@code caller}: this process, or the one that asked; whose end unbinds it. */
    static int bindFor(int caller, Intent service, String resolvedType, final IServiceConnection connection, long flags) {
        ServiceInfo info = resolve(service, resolvedType);
        if (info == null || connection == null) {
            HostLog.record("service.bind unresolved " + service);
            return 0;
        }
        if (HostBrowserProcess.refuses(info)) {
            HostLog.record("service.bind browser-child " + info.name);
            return 0;
        }
        if (denied(info, caller) != null) {
            return -1;
        }
        HostPackage other = HostPeer.elsewhere(info.packageName);
        if (other != null) {
            if (caller != Process.myUid()) {
                return 0;  // nobody asks this process for another's
            }
            Intent explicit = new Intent(service).setComponent(new ComponentName(info.packageName, info.name));
            synchronized (LOCK) {
                elsewhere.add(new Elsewhere(other, new Connection(connection, explicit, flags), resolvedType));
            }
            HostLog.record("service.bind elsewhere " + info.packageName + "/" + info.name);
            return HostPeer.bind(other, explicit, resolvedType, connection, flags) ? 1 : 0;
        }
        if (caller != Process.myUid()) {
            try {
                connection.asBinder().linkToDeath(new IBinder.DeathRecipient() {
                    @Override public void binderDied() {
                        unbind(connection);
                    }
                }, 0);
            } catch (RemoteException e) {
                return 0;  // the caller ended
            }
        }
        try {
            Record r;
            Connection added = new Connection(connection, new Intent(service), flags);
            IBinder published = null;
            boolean answered;
            synchronized (LOCK) {
                r = find(new ComponentName(info.packageName, info.name));
                if ((r == null || !r.created) && (flags & android.content.Context.BIND_AUTO_CREATE) == 0) {
                    // Not running and not auto-created: the connection waits
                    // until the service is started.
                    if (r == null) {
                        r = new Record(info);
                        records.add(r);
                    }
                    r.connect(added);
                    return 1;
                }
                r = ensure(info);
                r.connect(added);
                Binding b = added.binding;
                answered = b.received;
                published = b.published;
                if (!b.requested) {
                    request(r, b, false);
                } else if (b.rebind) {
                    request(r, b, true);
                } else {
                    b.bound = true;
                }
            }
            if (answered) {
                connection.connected(r.name, published, false);
            }
            return 1;
        } catch (RemoteException e) {
            HostLog.record("service.bind " + e);
            return 0;
        }
    }

    static void publish(IBinder token, Intent intent, IBinder service) {
        List<Connection> targets;
        ComponentName name;
        synchronized (LOCK) {
            Record r = find(token);
            if (r == null) {
                return;
            }
            Binding b = intent == null ? null : r.binding(intent);
            if (b == null || b.received) {
                return;
            }
            b.published = service;
            b.received = true;
            targets = new ArrayList<>();
            for (Connection c : r.connections) {
                if (c.binding == b) {
                    targets.add(c);
                }
            }
            name = r.name;
        }
        HostLog.record("service.publish " + name.getShortClassName() + " -> " + targets.size());
        for (Connection c : targets) {
            try {
                c.connection.connected(name, service, false);
            } catch (RemoteException e) {
                HostLog.record("service.connected " + e);
            }
        }
    }

    /** onUnbind returned true: the next client is told with onRebind; one that came meanwhile, now. */
    static void unbindFinished(IBinder token, Intent intent) {
        synchronized (LOCK) {
            Record r = find(token);
            Binding b = r == null || intent == null ? null : r.binding(intent);
            if (b == null) {
                return;
            }
            try {
                if (r.used(b)) {
                    request(r, b, true);
                } else {
                    b.rebind = true;
                }
            } catch (RemoteException e) {
                HostLog.record("service.unbindFinished " + e);
            }
        }
    }

    static boolean unbind(IServiceConnection connection) {
        if (connection == null) {
            return false;
        }
        List<Elsewhere> asked = new ArrayList<>();
        synchronized (LOCK) {
            for (int i = elsewhere.size() - 1; i >= 0; i--) {
                if (elsewhere.get(i).connection.connection.asBinder() == connection.asBinder()) {
                    asked.add(elsewhere.remove(i));
                }
            }
        }
        for (Elsewhere e : asked) {
            HostPeer.unbind(e.target, connection);
        }
        if (!asked.isEmpty()) {
            return true;
        }
        synchronized (LOCK) {
            boolean found = false;
            for (Record r : new ArrayList<>(records)) {
                for (int i = r.connections.size() - 1; i >= 0; i--) {
                    if (r.connections.get(i).connection.asBinder() == connection.asBinder()) {
                        r.connections.remove(i);
                        found = true;
                    }
                }
                if (!found || !r.created) {
                    continue;
                }
                try {
                    for (Binding b : r.bindings) {
                        if (b.bound && !r.used(b)) {
                            b.bound = false;
                            HostActivityLauncher.applicationThread().scheduleUnbindService(r.token, new Intent(b.intent));
                        }
                    }
                    destroyIfIdle(r);
                } catch (RemoteException e) {
                    HostLog.record("service.unbind " + e);
                }
            }
            return found;
        }
    }

    /**
     * A system user's process ended. Its services' connections hear it from
     * their binders ({@code linkToDeath}, in the original ServiceDispatcher);
     * those that asked for the service to be created are bound again, as
     * ActiveServices restarts a service that is bound.
     */
    static void gone(int user) {
        List<Elsewhere> again = new ArrayList<>();
        synchronized (LOCK) {
            for (Elsewhere e : elsewhere) {
                if (e.target.remoteUser() == user && (e.connection.flags & android.content.Context.BIND_AUTO_CREATE) != 0) {
                    again.add(e);
                }
            }
        }
        for (final Elsewhere e : again) {
            HostActivityLauncher.postDelayed(new Runnable() {
                @Override public void run() {
                    synchronized (LOCK) {
                        if (!elsewhere.contains(e)) {
                            return;
                        }
                    }
                    HostPeer.bind(e.target, e.connection.intent, e.type, e.connection.connection, e.connection.flags);
                }
            }, 1000);
        }
    }

    /** startForeground and stopForeground (id 0), with the service's notification. */
    static void foreground(IBinder token, int id, Notification notification, int flags) {
        int before;
        synchronized (LOCK) {
            Record r = find(token);
            if (r == null) {
                return;
            }
            r.foreground = id != 0;
            if (!r.info.packageName.equals(HostActivityLauncher.packageName())) {
                return;  // a system app's: nothing of it is shown
            }
            before = r.notification;
            // Detached, it is the app's own from now on; else it goes with the service.
            boolean kept = id == 0 && (flags & (Service.STOP_FOREGROUND_REMOVE | Service.STOP_FOREGROUND_DETACH)) == 0;
            r.notification = kept ? before : id;
            HostLog.record("service.foreground " + r.name.getShortClassName() + " " + r.foreground);
        }
        if (id == 0 && before != 0 && (flags & Service.STOP_FOREGROUND_REMOVE) != 0 || id != 0 && before != 0 && before != id) {
            HostNotifications.cancel(null, before, true);
        } else if (id == 0 && before != 0) {
            HostNotifications.leftForeground(before);
        }
        if (id != 0 && notification != null) {
            HostNotificationManager.get().postForeground(id, notification);
        }
    }

    static IBinder peek(Intent service, String resolvedType) {
        ServiceInfo info = resolve(service, resolvedType);
        synchronized (LOCK) {
            Record r = info == null ? null : find(new ComponentName(info.packageName, info.name));
            Binding b = r == null ? null : r.binding(service);
            return b == null ? null : b.published;
        }
    }

    /** Whether a service of the app is in the foreground. */
    static boolean inForeground() {
        synchronized (LOCK) {
            for (Record r : records) {
                if (r.created && r.foreground) {
                    return true;
                }
            }
        }
        return false;
    }

    static List<String> running() {
        List<String> names = new ArrayList<>();
        synchronized (LOCK) {
            for (Record r : records) {
                if (r.created) {
                    names.add(r.name.getShortClassName());
                }
            }
        }
        return Collections.unmodifiableList(names);
    }

    /** ActivityManager.getRunningServices: an app is told of its own. */
    static List<ActivityManager.RunningServiceInfo> describe(int max) {
        List<ActivityManager.RunningServiceInfo> result = new ArrayList<>();
        synchronized (LOCK) {
            for (Record r : records) {
                if (!r.created || result.size() >= max || !HostPermissions.ownUid(r.info.applicationInfo.uid)) {
                    continue;
                }
                ActivityManager.RunningServiceInfo info = new ActivityManager.RunningServiceInfo();
                info.service = r.name;
                info.pid = Process.myPid();
                info.uid = Process.myUid();
                info.process = r.info.processName;
                info.foreground = r.foreground;
                info.started = r.started;
                info.clientCount = r.connections.size();
                info.activeSince = r.since;
                info.lastActivityTime = r.since;
                info.flags = (r.started ? ActivityManager.RunningServiceInfo.FLAG_STARTED : 0)
                        | (r.foreground ? ActivityManager.RunningServiceInfo.FLAG_FOREGROUND : 0);
                result.add(info);
            }
        }
        return result;
    }
}
