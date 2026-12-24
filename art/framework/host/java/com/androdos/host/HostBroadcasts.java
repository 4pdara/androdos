// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityManager;
import android.app.IApplicationThread;
import android.app.PendingIntent;
import android.content.Context;
import android.content.IIntentReceiver;
import android.content.IIntentSender;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;
import android.content.res.CompatibilityInfo;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Process;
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
 * <p>Between processes (art/framework/SYSTEM-APPS.md "Processes of their
 * own"), {@link HostPeer} carries them: an explicit broadcast goes to the
 * package's process, one without a package to the receivers registered in every
 * process that runs. The receiving process decides, as BroadcastController
 * does: another UID reaches only an exported receiver whose permission it
 * holds, and only a receiver that holds the permissions the sender requires;
 * nobody but the system sends the platform's protected broadcasts. A pending
 * intent another process made is sent there, with its identity.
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
        final String permission;
        final boolean exported;

        Registration(IIntentReceiver receiver, IntentFilter filter, String permission, boolean exported) {
            this.receiver = receiver;
            this.filter = filter;
            this.permission = permission;
            this.exported = exported;
        }
    }

    private static final List<Registration> registered = new ArrayList<>();
    private static final List<String> ACCOUNTS_CHANGED = java.util.Arrays.asList(
            android.accounts.AccountManager.ACTION_VISIBLE_ACCOUNTS_CHANGED, android.accounts.AccountManager.LOGIN_ACCOUNTS_CHANGED_ACTION);
    private static final List<Sender> senders = new ArrayList<>();

    private HostBroadcasts() {}

    static Intent register(IIntentReceiver receiver, IntentFilter filter, String permission, int flags) {
        if (receiver != null && filter != null) {
            // Neither flag: an app for API 33 or older, or only system broadcasts (ContextImpl checked): exported.
            boolean exported = (flags & Context.RECEIVER_NOT_EXPORTED) == 0;
            synchronized (LOCK) {
                registered.add(new Registration(receiver, filter, permission, exported));
            }
            HostLog.record("broadcast.register " + filter.countActions() + " actions");
        }
        // Sticky broadcasts: a registration returns the first that matches, and
        // its receiver gets each of them, as ActivityManagerService does.
        Intent first = null;
        for (int i = 0; filter != null && i < filter.countActions(); i++) {
            Intent state = sticky(filter.getAction(i));
            if (state == null) {
                continue;
            }
            if (first == null) {
                first = state;
            }
            if (receiver != null) {
                toReceivers(java.util.Collections.singletonList(receiver), state, true);
            }
        }
        return first;
    }

    /** What the system's sticky broadcast of an action says now, or null: a device without one of it (no headset, no dock) has none. */
    private static Intent sticky(String action) {
        switch (action == null ? "" : action) {
            case android.net.ConnectivityManager.CONNECTIVITY_ACTION:
                return HostConnectivityManager.state();
            case Intent.ACTION_BATTERY_CHANGED:
                return HostBattery.state();
            case android.net.wifi.WifiManager.WIFI_STATE_CHANGED_ACTION:
                return HostWifiManager.wifiState();
            case android.net.wifi.WifiManager.NETWORK_STATE_CHANGED_ACTION:
                return HostWifiManager.networkState();
            case android.media.AudioManager.RINGER_MODE_CHANGED_ACTION:
                return new Intent(action).putExtra(android.media.AudioManager.EXTRA_RINGER_MODE, HostAudioService.ringer());
            case android.media.AudioManager.ACTION_SCO_AUDIO_STATE_UPDATED:
                return new Intent(action).putExtra(android.media.AudioManager.EXTRA_SCO_AUDIO_STATE,
                        android.media.AudioManager.SCO_AUDIO_STATE_DISCONNECTED);
            default:
                return null;
        }
    }

    /** The system's sticky broadcast, changed: to the run-time receivers alone, as Android sends this one since 7. */
    static void sticky(Intent intent) {
        List<IIntentReceiver> targets = new ArrayList<>();
        synchronized (LOCK) {
            for (Registration r : registered) {
                if (r.filter.hasAction(intent.getAction())) {
                    targets.add(r.receiver);
                }
            }
        }
        toReceivers(targets, intent, false);
    }

    private static void toReceivers(List<IIntentReceiver> targets, Intent intent, boolean initial) {
        IApplicationThread thread = HostActivityLauncher.applicationThread();
        for (IIntentReceiver receiver : targets) {
            try {
                if (thread != null) {
                    thread.scheduleRegisteredReceiver(receiver, new Intent(intent), 0, null, null,
                            false, initial, true, 0, ActivityManager.PROCESS_STATE_TOP, Process.SYSTEM_UID, "android");
                }
            } catch (RemoteException e) {
                HostLog.record("broadcast.receiver " + e);
            }
        }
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
    static int deliver(Intent intent, String resolvedType, String[] permissions, IIntentReceiver resultTo, int resultCode,
            String resultData, Bundle extras) {
        if (intent == null) {
            return ActivityManager.BROADCAST_SUCCESS;
        }
        int elsewhere = HostPeer.broadcast(intent, resolvedType, permissions, resultTo, resultCode, resultData, extras);
        String to = intent.getComponent() != null ? intent.getComponent().getPackageName() : intent.getPackage();
        if (to != null && HostPeer.elsewhere(to) != null) {
            HostLog.record("broadcast.send " + intent.getAction() + " -> process of " + to);
            if (elsewhere != 0 || resultTo == null) {
                return ActivityManager.BROADCAST_SUCCESS;  // the result comes from there
            }
        }
        deliver(Process.myUid(), HostActivityLauncher.packageName(), intent, resolvedType, permissions, resultTo, resultCode, resultData, extras);
        return ActivityManager.BROADCAST_SUCCESS;
    }

    /** What a device tells a system app after it started, once per start of its process here. */
    static void booted(String packageName, int uid) {
        if (HostPermissions.holds(android.Manifest.permission.RECEIVE_BOOT_COMPLETED, uid)) {
            for (String action : new String[] {Intent.ACTION_LOCKED_BOOT_COMPLETED, Intent.ACTION_BOOT_COMPLETED}) {
                deliverToManifest(Process.myUid(), "android", null, new Intent(action).setPackage(packageName), null, 0, null, null);
            }
        }
    }

    /** One another process sent, to this process's receivers. */
    static void deliverFor(int uid, String sender, Intent intent, String resolvedType, String[] permissions,
            IIntentReceiver resultTo, int resultCode, String resultData, Bundle extras) {
        if (ACCOUNTS_CHANGED.contains(intent.getAction()) && !HostSystemApps.forUid(uid).isEmpty()) {
            // The account manager's (HostAccounts, in the authenticator's process): it says only that.
            deliver(Process.myUid(), HostActivityLauncher.packageName(), new Intent(intent.getAction()).setPackage(intent.getPackage()),
                    null, null, null, 0, null, null);
            return;
        }
        if (intent.getAction() != null && HostSystemApps.protectedBroadcast(intent.getAction())) {
            System.err.println("ANDRODOS_BROADCAST_REFUSED protected action=" + intent.getAction() + " from=" + sender);
            return;
        }
        deliver(uid, sender, intent, resolvedType, permissions, resultTo, resultCode, resultData, extras);
    }

    /** Whether a receiver of this process gets a broadcast of {@code uid}. */
    private static boolean allowed(int uid, String[] required, boolean exported, String permission) {
        if (uid == Process.myUid()) {
            return true;
        }
        if (!exported || permission != null && !HostPermissions.holds(permission, uid)) {
            return false;
        }
        if (required != null) {
            for (String needed : required) {
                if (needed != null && !HostPermissions.holds(needed, Process.myUid())) {
                    return false;
                }
            }
        }
        return true;
    }

    private static void deliver(int uid, String sender, Intent intent, String resolvedType, String[] permissions,
            IIntentReceiver resultTo, int resultCode, String resultData, Bundle extras) {
        List<IIntentReceiver> targets = new ArrayList<>();
        synchronized (LOCK) {
            for (Registration r : registered) {
                if (uid != Process.myUid() && intent.getComponent() != null || !allowed(uid, permissions, r.exported, r.permission)) {
                    continue;
                }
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
        for (IIntentReceiver receiver : targets) {
            try {
                if (thread != null) {
                    thread.scheduleRegisteredReceiver(receiver, new Intent(intent), resultCode, resultData, extras,
                            false, false, true, 0, ActivityManager.PROCESS_STATE_TOP, uid, sender);
                } else {
                    receiver.performReceive(new Intent(intent), resultCode, resultData, extras, false, false, 0);
                }
                delivered++;
            } catch (RemoteException e) {
                HostLog.record("broadcast.receiver " + e);
            }
        }
        delivered += deliverToManifest(uid, sender, permissions, intent, resolvedType, resultCode, resultData, extras);
        HostLog.record("broadcast.send " + intent.getAction() + (uid == Process.myUid() ? "" : " from " + sender) + " -> " + delivered);
        if (resultTo != null) {
            try {
                resultTo.performReceive(new Intent(intent), resultCode, resultData, extras, false, false, 0);
            } catch (RemoteException e) {
                HostLog.record("broadcast.result " + e);
            }
        }
    }

    private static int deliverToManifest(int uid, String sender, String[] permissions, Intent intent, String resolvedType, int resultCode, String resultData,
            Bundle extras) {
        HostPackageManager packages = HostActivityLauncher.packages();
        IApplicationThread thread = HostActivityLauncher.applicationThread();
        if (packages == null || thread == null) {
            return 0;
        }
        if (intent.getComponent() == null && intent.getPackage() == null) {
            return 0;
        }
        @SuppressWarnings("unchecked")
        List<ResolveInfo> receivers = packages.queryIntentReceivers(intent, resolvedType, 0, 0).getList();
        int count = 0;
        for (ResolveInfo r : receivers) {
            ActivityInfo info = r.activityInfo;
            if (info == null || HostPeer.elsewhere(info.packageName) != null) {
                continue;
            }
            if (!allowed(uid, permissions, info.exported, info.permission)) {
                System.err.println("ANDRODOS_BROADCAST_REFUSED receiver=" + info.packageName + "/" + info.name + " from=" + sender
                        + " reason=" + (!info.exported ? "not-exported" : "permission"));
                continue;
            }
            Intent copy = new Intent(intent);
            copy.setComponent(new android.content.ComponentName(info.packageName, info.name));
            try {
                thread.scheduleReceiver(copy, info, CompatibilityInfo.DEFAULT_COMPATIBILITY_INFO, resultCode, resultData,
                        extras, false, true, 0, ActivityManager.PROCESS_STATE_TOP, uid, sender);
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

        /** The intent to send now; a one-shot sender ends with it. */
        Intent use(Intent fillIn) {
            Intent intent = new Intent(intents[intents.length - 1]);
            if (fillIn != null && !immutable()) {
                intent.fillIn(fillIn, 0);
            }
            if ((flags & PendingIntent.FLAG_ONE_SHOT) != 0) {
                cancel(this);
            }
            return intent;
        }

        String type() {
            return resolvedTypes != null && resolvedTypes.length > 0 ? resolvedTypes[resolvedTypes.length - 1] : null;
        }

        boolean immutable() {
            return (flags & PendingIntent.FLAG_IMMUTABLE) != 0;
        }

        @Override
        public void send(int code, Intent fillIn, String resolvedType, IBinder whitelistToken,
                IIntentReceiver finishedReceiver, String requiredPermission, Bundle options) {
            // Whoever sends it, what it starts is its creator's.
            long identity = Binder.clearCallingIdentity();
            try {
                HostBroadcasts.send(this, code, fillIn, resolvedType, finishedReceiver, requiredPermission);
            } finally {
                Binder.restoreCallingIdentity(identity);
            }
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

    static int send(IIntentSender target, int code, Intent fillIn, String resolvedType, IIntentReceiver finishedReceiver,
            String requiredPermission) {
        Sender s = find(target);
        if (s == null && target != null && HostPeer.maker(target.asBinder()) != null) {
            try {
                target.send(code, fillIn, resolvedType, null, finishedReceiver, requiredPermission, null);
                HostLog.record("pending.send elsewhere");
                return ActivityManager.START_SUCCESS;
            } catch (RemoteException e) {
                return ActivityManager.START_CANCELED;
            }
        }
        if (s == null || s.canceled) {
            return ActivityManager.START_CANCELED;
        }
        Intent intent = s.use(fillIn);
        String type = s.type();
        int result = ActivityManager.START_SUCCESS;
        switch (s.type) {
            case ActivityManager.INTENT_SENDER_BROADCAST:
                deliver(intent, type, requiredPermission == null ? null : new String[] {requiredPermission}, finishedReceiver, code, null, null);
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
                System.err.println("ANDRODOS_HOST_UNSUPPORTED pending intent type " + s.type + " " + HostLog.withoutPosition(HostLog.withoutLink(intent.toString())));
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
