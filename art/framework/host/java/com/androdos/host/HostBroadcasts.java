// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityManager;
import android.app.IApplicationThread;
import android.app.PendingIntent;
import android.content.IIntentReceiver;
import android.content.IIntentSender;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;
import android.content.res.CompatibilityInfo;
import android.os.Bundle;
import android.os.IBinder;
import android.os.RemoteException;

import com.android.internal.os.IResultReceiver;

import java.util.ArrayList;
import java.util.List;
import java.util.Objects;

/**
 * Broadcasts and pending intents inside the app's process, as the activity
 * manager provides them on a device for one app.
 *
 * <p>Broadcasts: receivers the app registers at run time get every matching
 * broadcast it sends; receivers declared in its manifest get explicit ones
 * (component or package set), as Android 8+ delivers to manifest receivers.
 * Delivery is in order, each receiver once, not ordered-result chained (the
 * result receiver, if any, is called last with the initial result).
 *
 * <p>Pending intents: one sender per key (type, package, request code,
 * {@link Intent#filterEquals} of the intents), with NO_CREATE, CANCEL_CURRENT,
 * UPDATE_CURRENT, ONE_SHOT and IMMUTABLE as Android defines them. Sending a
 * broadcast one delivers it as above; an activity one starts the activity; a
 * service one starts the app's service ({@link HostServiceRecords}).
 */
final class HostBroadcasts {
    private static final Object LOCK = new Object();

    private static final class Registration {
        final IIntentReceiver receiver;
        final IntentFilter filter;

        Registration(IIntentReceiver receiver, IntentFilter filter) {
            this.receiver = receiver;
            this.filter = filter;
        }
    }

    private static final List<Registration> registered = new ArrayList<>();
    private static final List<Sender> senders = new ArrayList<>();

    private HostBroadcasts() {}

    static Intent register(IIntentReceiver receiver, IntentFilter filter) {
        if (receiver != null && filter != null) {
            synchronized (LOCK) {
                registered.add(new Registration(receiver, filter));
            }
            HostLog.record("broadcast.register " + filter.countActions() + " actions");
        }
        // No sticky broadcasts exist (no battery or connectivity state is
        // published), so a registration returns none.
        return null;
    }

    static void unregister(IIntentReceiver receiver) {
        if (receiver == null) {
            return;
        }
        synchronized (LOCK) {
            for (int i = registered.size() - 1; i >= 0; i--) {
                if (registered.get(i).receiver.asBinder() == receiver.asBinder()) {
                    registered.remove(i);
                }
            }
        }
    }

    static List<IntentFilter> filters(IIntentReceiver receiver) {
        List<IntentFilter> result = new ArrayList<>();
        synchronized (LOCK) {
            for (Registration r : registered) {
                if (receiver != null && r.receiver.asBinder() == receiver.asBinder()) {
                    result.add(r.filter);
                }
            }
        }
        return result;
    }

    /** Sends a broadcast from the app: run-time receivers, then manifest ones. */
    static int deliver(Intent intent, String resolvedType, IIntentReceiver resultTo, int resultCode,
            String resultData, Bundle extras) {
        if (intent == null) {
            return ActivityManager.BROADCAST_SUCCESS;
        }
        List<IIntentReceiver> targets = new ArrayList<>();
        synchronized (LOCK) {
            for (Registration r : registered) {
                if (r.filter.match(intent.getAction(), resolvedType != null ? resolvedType : intent.getType(),
                        intent.getScheme(), intent.getData(), intent.getCategories(), "AndroDosBroadcast") >= 0) {
                    targets.add(r.receiver);
                }
            }
        }
        int delivered = 0;
        // Through the app's thread, as the activity manager delivers to
        // run-time receivers (scheduleRegisteredReceiver; calling the receiver
        // directly is what Android 16 logs as a raw IIntentReceiver call).
        IApplicationThread thread = HostActivityLauncher.applicationThread();
        String own = HostActivityLauncher.packageName();
        for (IIntentReceiver receiver : targets) {
            try {
                if (thread != null) {
                    thread.scheduleRegisteredReceiver(receiver, new Intent(intent), resultCode, resultData, extras,
                            false, false, true, 0, ActivityManager.PROCESS_STATE_TOP, android.os.Process.myUid(), own);
                } else {
                    receiver.performReceive(new Intent(intent), resultCode, resultData, extras, false, false, 0);
                }
                delivered++;
            } catch (RemoteException e) {
                HostLog.record("broadcast.receiver " + e);
            }
        }
        delivered += deliverToManifest(intent, resolvedType, resultCode, resultData, extras);
        HostLog.record("broadcast.send " + intent.getAction() + " -> " + delivered);
        if (resultTo != null) {
            try {
                resultTo.performReceive(new Intent(intent), resultCode, resultData, extras, false, false, 0);
            } catch (RemoteException e) {
                HostLog.record("broadcast.result " + e);
            }
        }
        return ActivityManager.BROADCAST_SUCCESS;
    }

    private static int deliverToManifest(Intent intent, String resolvedType, int resultCode, String resultData,
            Bundle extras) {
        HostPackageManager packages = HostActivityLauncher.packages();
        IApplicationThread thread = HostActivityLauncher.applicationThread();
        if (packages == null || thread == null) {
            return 0;
        }
        String own = HostActivityLauncher.packageName();
        boolean explicit = intent.getComponent() != null || (intent.getPackage() != null && intent.getPackage().equals(own));
        if (!explicit) {
            return 0;
        }
        @SuppressWarnings("unchecked")
        List<ResolveInfo> receivers = packages.queryIntentReceivers(intent, resolvedType, 0, 0).getList();
        int count = 0;
        for (ResolveInfo r : receivers) {
            ActivityInfo info = r.activityInfo;
            if (info == null) {
                continue;
            }
            Intent copy = new Intent(intent);
            copy.setComponent(new android.content.ComponentName(info.packageName, info.name));
            try {
                thread.scheduleReceiver(copy, info, CompatibilityInfo.DEFAULT_COMPATIBILITY_INFO, resultCode, resultData,
                        extras, false, true, 0, ActivityManager.PROCESS_STATE_TOP, info.applicationInfo.uid, own);
                count++;
            } catch (RemoteException e) {
                HostLog.record("broadcast.manifest " + info.name + " " + e);
            }
        }
        return count;
    }

    /** One pending intent (the system side of a PendingIntent). */
    static final class Sender extends IIntentSender.Stub {
        final int type;
        final String packageName;
        final int requestCode;
        final Intent[] intents;
        final String[] resolvedTypes;
        final int flags;
        boolean canceled;
        final List<IResultReceiver> cancelListeners = new ArrayList<>();

        Sender(int type, String packageName, int requestCode, Intent[] intents, String[] resolvedTypes, int flags) {
            this.type = type;
            this.packageName = packageName;
            this.requestCode = requestCode;
            this.intents = intents;
            this.resolvedTypes = resolvedTypes;
            this.flags = flags;
        }

        boolean sameKey(int type, String packageName, int requestCode, Intent[] intents, String[] resolvedTypes) {
            if (this.type != type || this.requestCode != requestCode || !Objects.equals(this.packageName, packageName)
                    || this.intents.length != intents.length) {
                return false;
            }
            for (int i = 0; i < intents.length; i++) {
                if (!this.intents[i].filterEquals(intents[i])) {
                    return false;
                }
                String a = this.resolvedTypes != null && i < this.resolvedTypes.length ? this.resolvedTypes[i] : null;
                String b = resolvedTypes != null && i < resolvedTypes.length ? resolvedTypes[i] : null;
                if (!Objects.equals(a, b)) {
                    return false;
                }
            }
            return true;
        }

        boolean immutable() {
            return (flags & PendingIntent.FLAG_IMMUTABLE) != 0;
        }

        @Override
        public void send(int code, Intent fillIn, String resolvedType, IBinder whitelistToken,
                IIntentReceiver finishedReceiver, String requiredPermission, Bundle options) {
            HostBroadcasts.send(this, code, fillIn, resolvedType, finishedReceiver);
        }
    }

    static IIntentSender get(int type, String packageName, int requestCode, Intent[] intents, String[] resolvedTypes,
            int flags) {
        if (intents == null || intents.length == 0) {
            return null;
        }
        Intent[] copies = new Intent[intents.length];
        for (int i = 0; i < intents.length; i++) {
            copies[i] = new Intent(intents[i]);
        }
        synchronized (LOCK) {
            Sender existing = null;
            for (Sender s : senders) {
                if (!s.canceled && s.sameKey(type, packageName, requestCode, copies, resolvedTypes)) {
                    existing = s;
                    break;
                }
            }
            if ((flags & PendingIntent.FLAG_NO_CREATE) != 0) {
                return existing;
            }
            if (existing != null && (flags & PendingIntent.FLAG_CANCEL_CURRENT) != 0) {
                cancel(existing);
                existing = null;
            }
            if (existing != null) {
                if ((flags & PendingIntent.FLAG_UPDATE_CURRENT) != 0) {
                    for (int i = 0; i < copies.length; i++) {
                        existing.intents[i].replaceExtras(copies[i].getExtras());
                    }
                }
                return existing;
            }
            Sender created = new Sender(type, packageName, requestCode, copies, resolvedTypes, flags);
            senders.add(created);
            HostLog.record("pending.create type=" + type + " " + copies[copies.length - 1]);
            return created;
        }
    }

    static Sender find(IIntentSender sender) {
        if (sender == null) {
            return null;
        }
        synchronized (LOCK) {
            for (Sender s : senders) {
                if (s.asBinder() == sender.asBinder()) {
                    return s;
                }
            }
        }
        return null;
    }

    static void cancel(IIntentSender sender) {
        Sender s = find(sender);
        if (s == null) {
            return;
        }
        List<IResultReceiver> listeners;
        synchronized (LOCK) {
            if (s.canceled) {
                return;
            }
            s.canceled = true;
            senders.remove(s);
            listeners = new ArrayList<>(s.cancelListeners);
            s.cancelListeners.clear();
        }
        for (IResultReceiver listener : listeners) {
            try {
                listener.send(ActivityManager.INTENT_SENDER_ACTIVITY, null);
            } catch (RemoteException e) {
                HostLog.record("pending.cancelListener " + e);
            }
        }
    }

    static boolean addCancelListener(IIntentSender sender, IResultReceiver receiver) {
        Sender s = find(sender);
        synchronized (LOCK) {
            if (s == null || s.canceled) {
                return false;
            }
            if (receiver != null) {
                s.cancelListeners.add(receiver);
            }
            return true;
        }
    }

    static void removeCancelListener(IIntentSender sender, IResultReceiver receiver) {
        Sender s = find(sender);
        if (s != null && receiver != null) {
            synchronized (LOCK) {
                for (int i = s.cancelListeners.size() - 1; i >= 0; i--) {
                    if (s.cancelListeners.get(i).asBinder() == receiver.asBinder()) {
                        s.cancelListeners.remove(i);
                    }
                }
            }
        }
    }

    static int send(IIntentSender target, int code, Intent fillIn, String resolvedType, IIntentReceiver finishedReceiver) {
        Sender s = find(target);
        if (s == null || s.canceled) {
            return ActivityManager.START_CANCELED;
        }
        Intent intent = new Intent(s.intents[s.intents.length - 1]);
        if (fillIn != null && !s.immutable()) {
            intent.fillIn(fillIn, 0);
        }
        String type = s.resolvedTypes != null && s.resolvedTypes.length > 0 ? s.resolvedTypes[s.resolvedTypes.length - 1] : null;
        if ((s.flags & PendingIntent.FLAG_ONE_SHOT) != 0) {
            cancel(s);
        }
        int result = ActivityManager.START_SUCCESS;
        switch (s.type) {
            case ActivityManager.INTENT_SENDER_BROADCAST:
                deliver(intent, type, finishedReceiver, code, null, null);
                return result;
            case ActivityManager.INTENT_SENDER_ACTIVITY:
                result = HostTask.startActivity(intent, type, null, null, -1);
                break;
            case ActivityManager.INTENT_SENDER_SERVICE:
            case ActivityManager.INTENT_SENDER_FOREGROUND_SERVICE:
                result = HostServiceRecords.start(intent, type) != null
                        ? ActivityManager.START_SUCCESS : ActivityManager.START_CANCELED;
                break;
            default:
                HostLog.record("pending.send unsupported type=" + s.type + " " + intent);
                System.err.println("ANDRODOS_HOST_UNSUPPORTED pending intent type " + s.type + " " + HostLog.withoutPosition(intent.toString()));
                result = ActivityManager.START_CANCELED;
        }
        if (finishedReceiver != null) {
            try {
                finishedReceiver.performReceive(intent, 0, null, null, false, false, 0);
            } catch (RemoteException e) {
                HostLog.record("pending.finished " + e);
            }
        }
        return result;
    }
}
