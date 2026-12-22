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

        Connection(IServiceConnection connection, Intent intent, long flags) {
            this.connection = connection;
            this.intent = intent;
            this.flags = flags;
        }
    }

    private static final class Record {
        final IBinder token = new Binder();
        final ServiceInfo info;
        final ComponentName name;
        boolean created;
        boolean started;
        int lastStartId;
        IBinder published;
        boolean bindRequested;
        boolean foreground;
        int notification;  // the one it shows while it runs in the foreground, or 0
        final List<Connection> connections = new ArrayList<>();

        Record(ServiceInfo info) {
            this.info = info;
            this.name = new ComponentName(info.packageName, info.name);
        }
    }

    private static final List<Record> records = new ArrayList<>();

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
    private static String denied(ServiceInfo info, Intent service) {
        if (HostSystemApps.find(info.packageName) == null) {
            return null;  // the app's own service
        }
        int caller = Binder.getCallingUid();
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
        thread.scheduleCreateService(r.token, info, CompatibilityInfo.DEFAULT_COMPATIBILITY_INFO,
                ActivityManager.PROCESS_STATE_SERVICE);
        if (HostSystemApps.find(info.packageName) != null) {
            HostSystemApps.keepContextClassLoader();
        }
        r.created = true;
        HostLog.record("service.create " + r.name.getShortClassName());
        return r;
    }

    static ComponentName start(Intent service, String resolvedType) {
        ServiceInfo info = resolve(service, resolvedType);
        if (info == null) {
            HostLog.record("service.start unresolved " + service);
            return null;
        }
        String denial = denied(info, service);
        if (denial != null) {
            return new ComponentName("!", denial);
        }
        try {
            Record r;
            int startId;
            synchronized (LOCK) {
                r = ensure(info);
                r.started = true;
                startId = ++r.lastStartId;
            }
            boolean pendingBind;
            Intent bindIntent = null;
            synchronized (LOCK) {
                // Connections that waited for the service (bound without
                // BIND_AUTO_CREATE) are bound now that it exists.
                pendingBind = !r.connections.isEmpty() && !r.bindRequested;
                if (pendingBind) {
                    r.bindRequested = true;
                    bindIntent = new Intent(r.connections.get(0).intent);
                }
            }
            if (pendingBind) {
                HostActivityLauncher.applicationThread().scheduleBindService(r.token, bindIntent, false,
                        ActivityManager.PROCESS_STATE_SERVICE, 0);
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
        ServiceInfo info = resolve(service, resolvedType);
        if (info == null) {
            return 0;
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
        ServiceInfo info = resolve(service, resolvedType);
        if (info == null || connection == null) {
            HostLog.record("service.bind unresolved " + service);
            return 0;
        }
        if (denied(info, service) != null) {
            return -1;
        }
        try {
            Record r;
            IBinder published;
            boolean requestBind;
            synchronized (LOCK) {
                r = find(new ComponentName(info.packageName, info.name));
                if ((r == null || !r.created) && (flags & android.content.Context.BIND_AUTO_CREATE) == 0) {
                    // Not running and not auto-created: the connection waits
                    // until the service is started.
                    if (r == null) {
                        r = new Record(info);
                        records.add(r);
                    }
                    r.connections.add(new Connection(connection, new Intent(service), flags));
                    return 1;
                }
                r = ensure(info);
                r.connections.add(new Connection(connection, new Intent(service), flags));
                published = r.published;
                requestBind = !r.bindRequested;
                r.bindRequested = true;
            }
            if (requestBind) {
                HostActivityLauncher.applicationThread().scheduleBindService(r.token, new Intent(service), false,
                        ActivityManager.PROCESS_STATE_SERVICE, 0);
                HostLog.record("service.bind " + r.name.getShortClassName());
            } else if (published != null) {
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
            r.published = service;
            targets = new ArrayList<>(r.connections);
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

    static boolean unbind(IServiceConnection connection) {
        if (connection == null) {
            return false;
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
                if (found && r.connections.isEmpty() && r.created && r.bindRequested) {
                    try {
                        HostActivityLauncher.applicationThread().scheduleUnbindService(r.token, new Intent().setComponent(r.name));
                        r.bindRequested = false;
                        r.published = null;
                        destroyIfIdle(r);
                    } catch (RemoteException e) {
                        HostLog.record("service.unbind " + e);
                    }
                }
            }
            return found;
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
            return r == null ? null : r.published;
        }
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
}
