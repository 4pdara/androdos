// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityManager;
import android.app.ActivityThread;
import android.app.ResultInfo;
import android.app.servertransaction.ActivityConfigurationChangeItem;
import android.app.servertransaction.ActivityRelaunchItem;
import android.app.servertransaction.ActivityResultItem;
import android.app.servertransaction.ClientTransactionItem;
import android.app.servertransaction.DestroyActivityItem;
import android.app.servertransaction.LaunchActivityItem;
import android.app.servertransaction.NewIntentItem;
import android.app.servertransaction.PauseActivityItem;
import android.app.servertransaction.ResumeActivityItem;
import android.app.servertransaction.StartActivityItem;
import android.app.servertransaction.StopActivityItem;
import android.content.ComponentName;
import android.content.IIntentSender;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.content.res.TypedArray;
import android.graphics.Rect;
import android.os.Binder;
import android.os.IBinder;
import android.os.SystemClock;
import android.util.MergedConfiguration;
import android.window.ActivityWindowInfo;

import com.android.internal.content.ReferrerIntent;

import java.util.ArrayList;
import java.util.List;

/**
 * The app's task in the product run (A3/M2; art/framework/ACTIVITY-HOST.md):
 * the back stack ActivityTaskManagerService keeps for one task, driven by the
 * same lifecycle reports. The app starts activities of its own package
 * ({@code startActivity}, resolved by {@link HostPackageManager}; other
 * intents are not resolved, so the app sees {@code ActivityNotFoundException}),
 * finishes them with results ({@code ActivityResultItem} before the caller
 * resumes), and closing the desktop window finishes the whole task.
 *
 * <p>Order, as on a device: the top activity pauses, then the next one
 * launches or resumes, then the covered one stops (unless the new one is
 * translucent or floating) and a finished one is destroyed. When the last
 * activity is destroyed the task, and the product run, ends. Every
 * transition is posted to the main thread, as after a round trip to
 * system_server.
 *
 * <p>An activity of another package's process (art/framework/SYSTEM-APPS.md
 * "Processes of their own") is started there, in its own window: this task
 * keeps its place and gets the result ({@link HostPeer.Result}). An activity
 * here that another process started ({@link Origin}) answers it. A system
 * app's process has no first activity and no end: its task is empty between
 * the activities others start. On a device those are in the task of the app
 * that started them and go with it; here they go when that app's process ends
 * ({@link #gone}), also those they started themselves, in any process.
 */
final class HostTask {
    static final int TASK_ID = 1;
    private static final Object LOCK = new Object();
    private static final List<Record> stack = new ArrayList<>();
    private static final List<Record> pending = new ArrayList<>();
    private static Intent root;  // what started the task, also when that activity is gone
    private static ActivityInfo first;  // the launcher activity
    private static int idents;
    private static boolean closing;
    private static boolean ended;
    private static Place place = Place.SCREEN;
    private static int leavings;       // how often it left the screen
    private static boolean userLeaves; // by the user, not by moveTaskToBack
    private static boolean comesBack;  // something started in it, or was delivered to it, while it was minimised
    private static long asked = Long.MIN_VALUE / 2;  // asked()

    /**
     * Where the task is: on the screen, in the taskbar (minimised), or without
     * a window behind its icon in the notification area ({@link HostBackground}).
     * In the last two it is behind the Home screen for the app ({@link #leave}).
     */
    private enum Place { SCREEN, TASKBAR, HIDDEN }

    /** How long a start brings the app back after {@link #asked}: Android's grace period (BackgroundActivityStartController). */
    private static final long GRACE_MILLIS = 10_000;

    private enum State { LAUNCHING, RESUMED, PAUSING, PAUSED, STOPPING, STOPPED, DESTROYING, DESTROYED }

    /** The process that started an activity here. */
    private static final class Origin {
        final int uid;
        final String packageName;
        final IBinder caller;  // a HostPeer.Result, or null when no result is wanted
        final ComponentName from;

        Origin(int uid, String packageName, IBinder caller, ComponentName from) {
            this.uid = uid;
            this.packageName = packageName;
            this.caller = caller;
            this.from = from;
        }
    }

    private static final class Record {
        final Origin origin;
        /** Where the result goes instead, once (FLAG_ACTIVITY_FORWARD_RESULT moves it). */
        IBinder answerTo;
        final IBinder token = new HostActivityToken();
        final ActivityInfo info;
        final Intent intent;
        Record resultTo;
        String resultWho;
        int requestCode;
        final boolean translucent;
        final List<ResultInfo> results = new ArrayList<>();
        final List<ReferrerIntent> newIntents = new ArrayList<>();
        State state = State.LAUNCHING;
        boolean finishing;
        boolean launched;
        /** The app's process whose task it is in, when another's; it ends with that. Else 0. */
        int client;
        /** Stopped with the task (leave), not behind another activity: its desktop window stays, minimised. */
        boolean parked;
        /** Configuration changes it gets when it is resumed. */
        int missed;

        Record(ActivityInfo info, Intent intent, Record resultTo, String resultWho, int requestCode, Origin origin, int client) {
            this.origin = origin;
            this.client = client;
            this.answerTo = origin == null ? null : origin.caller;
            this.info = info;
            this.intent = intent;
            this.resultTo = resultTo;
            this.resultWho = resultWho;
            this.requestCode = requestCode;
            this.translucent = translucent(info);
        }

        /** The result for the process that waits for it, if one does. */
        void answer(int code, Intent data) {
            IBinder to = answerTo;
            answerTo = null;
            if (to != null) {
                HostPeer.answer(to, code, data);
            }
        }

        String name() {
            return info.name.substring(info.name.lastIndexOf('.') + 1);
        }

        /**
         * The account request this screen was to answer (AccountAuthenticatorActivity
         * does it in finish()), when the user closed the desktop window instead:
         * the app that asked is told that it was cancelled. A request that was
         * answered before takes no second answer.
         */
        android.accounts.AccountAuthenticatorResponse request() {
            try {
                Intent copy = new Intent(intent);
                copy.setExtrasClassLoader(android.accounts.AccountAuthenticatorResponse.class.getClassLoader());
                return copy.getParcelableExtra(android.accounts.AccountManager.KEY_ACCOUNT_AUTHENTICATOR_RESPONSE,
                        android.accounts.AccountAuthenticatorResponse.class);
            } catch (RuntimeException e) {
                HostLog.record("task.request " + e);  // extras the host cannot read
                return null;
            }
        }

        /** Whether it runs this activity, also when it was started by an alias of it (ActivityRecord.mActivityComponent). */
        boolean runs(ActivityInfo other) {
            return (info.targetActivity != null ? info.targetActivity : info.name).equals(
                    other.targetActivity != null ? other.targetActivity : other.name);
        }
    }

    private HostTask() {}

    /** Whether the activity's theme is translucent or floating (it does not cover the one below). */
    private static boolean translucent(ActivityInfo info) {
        try {
            Resources resources = info.packageName.equals(HostActivityLauncher.packageName())
                    ? ActivityThread.currentApplication().getResources()
                    : ActivityThread.currentApplication().getPackageManager().getResourcesForApplication(info.applicationInfo);
            Resources.Theme theme = resources.newTheme();
            theme.applyStyle(info.getThemeResource(), true);
            TypedArray a = theme.obtainStyledAttributes(com.android.internal.R.styleable.Window);
            try {
                return ActivityInfo.isTranslucentOrFloating(a);
            } finally {
                a.recycle();
            }
        } catch (RuntimeException | android.content.pm.PackageManager.NameNotFoundException e) {
            HostLog.record("task.translucent " + info.name + " " + e);
            return false;
        }
    }

    /** The launcher activity, after bindApplication. */
    static void start(ActivityInfo launcher, Intent intent) {
        synchronized (LOCK) {
            root = intent;
            first = launcher;
            pending.add(new Record(launcher, intent, null, null, -1, null, 0));
        }
        post();
    }

    /** The app runs because something was sent to it: no activity, until the user opens it ({@link #show}). */
    static void startHidden(ActivityInfo launcher) {
        HostCompositor.background(true);
        synchronized (LOCK) {
            first = launcher;
            left(Place.HIDDEN, true);
            HostLog.record("task.startHidden");
        }
    }

    private static Record find(IBinder token) {
        for (Record r : stack) {
            if (r.token == token) {
                return r;
            }
        }
        return null;
    }

    /**
     * The activity under a translucent or floating one, which it is shown
     * over; null for an activity that covers what is below it, or when the
     * one below is finishing.
     */
    static IBinder below(IBinder token) {
        synchronized (LOCK) {
            Record r = find(token);
            int index = r == null || !r.translucent ? 0 : stack.indexOf(r);
            return index > 0 && !stack.get(index - 1).finishing ? stack.get(index - 1).token : null;
        }
    }

    private static Record top() {
        return stack.isEmpty() ? null : stack.get(stack.size() - 1);
    }

    /** IActivityTaskManager.startActivity from the app. */
    static int startActivity(Intent intent, String resolvedType, IBinder resultTo, String resultWho, int requestCode) {
        return startActivity(intent, resolvedType, resultTo, resultWho, requestCode, null, clientOf(resultTo));
    }

    /** What an activity starts is in its task; what a call starts (a PendingIntent that is sent), in the caller's. */
    private static int clientOf(IBinder starting) {
        synchronized (LOCK) {
            Record r = starting == null ? null : find(starting);
            if (r != null) {
                return r.client;
            }
        }
        return HostPeer.client(0);
    }

    /**
     * An app's process ended, and its task with it: the activities here that
     * were in it finish, and none of its requests starts another. Those of
     * other apps stay.
     */
    static void gone(int client) {
        int count = 0;
        synchronized (LOCK) {
            for (java.util.Iterator<Record> i = pending.iterator(); i.hasNext(); ) {
                Record r = i.next();
                if (r.client == client) {
                    r.answer(android.app.Activity.RESULT_CANCELED, null);
                    i.remove();
                    count++;
                }
            }
            for (Record r : stack) {
                if (r.client == client && !r.finishing) {
                    r.finishing = true;
                    count++;
                }
            }
        }
        if (count > 0) {
            System.err.println("ANDRODOS_TASK_CLOSED client=" + client + " activities=" + count);
            System.err.flush();
            HostLog.record("task.gone client=" + client + " activities=" + count);
            post();
        }
    }

    private static void refuse(ActivityInfo info, int uid, String packageName, String reason) {
        System.err.println("ANDRODOS_ACTIVITY_REFUSED activity=" + info.packageName + "/" + info.name + " from=" + packageName + " reason=" + reason);
        System.err.flush();
        HostLog.record("task.refused " + info.name + " uid=" + uid + " " + reason);
    }

    /** ActivityTaskSupervisor.checkStartAnyActivityPermission: why {@code uid} may not start it, or null. */
    private static String denied(ActivityInfo info, int uid) {
        return uid == info.applicationInfo.uid ? null : !info.exported ? "not-exported"
                : info.permission != null && !HostPermissions.holds(info.permission, uid) ? "permission" : null;
    }

    /** An activity of this process for another ({@link HostPeer}), which names it; {@code caller} hears the result; {@code client}: {@link Record#client}. */
    static int startFor(int uid, String packageName, Intent intent, String resolvedType, IBinder caller, ComponentName from, int client) {
        ComponentName component = intent.getComponent();
        ActivityInfo info = component == null || HostPeer.elsewhere(component.getPackageName()) != null ? null
                : HostActivityLauncher.packages().getActivityInfo(component, 0, 0);
        if (info == null) {
            return ActivityManager.START_CLASS_NOT_FOUND;
        }
        String reason = denied(info, uid);
        if (reason != null) {
            refuse(info, uid, packageName, reason);
            return ActivityManager.START_PERMISSION_DENIED;
        }
        return startActivity(intent, resolvedType, null, null, -1, new Origin(uid, packageName, caller,
                from != null && java.util.Arrays.asList(orEmpty(HostActivityLauncher.packages().getPackagesForUid(uid))).contains(from.getPackageName())
                        ? from : null), client);
    }

    private static String[] orEmpty(String[] names) {
        return names == null ? new String[0] : names;
    }

    /** A link from the user's browser: only an activity that says it takes links from there, as on a phone. */
    static boolean link(android.net.Uri address) {
        Intent intent = new Intent(Intent.ACTION_VIEW, address).addCategory(Intent.CATEGORY_BROWSABLE).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        ResolveInfo resolved = HostActivityLauncher.packages().resolveIntent(intent, null, android.content.pm.PackageManager.MATCH_DEFAULT_ONLY, 0);
        ActivityInfo info = resolved == null ? null : resolved.activityInfo;
        if (info == null || !info.exported || HostDesktop.is(info) || !HostActivityLauncher.packageName().equals(info.packageName)) {
            HostLog.record("task.link without an activity");
            return false;
        }
        int result = startActivity(intent, null, null, null, -1, null, 0);
        HostLog.record("task.link " + info.name + " " + result);
        return ActivityManager.isStartResultSuccessful(result);
    }

    /** The activity of a PendingIntent of this process, for another that sends it: started as its creator. */
    static int startSender(HostBroadcasts.Sender sender, Intent fillIn, String resolvedType, IBinder caller, int client) {
        if (sender.canceled || sender.type != ActivityManager.INTENT_SENDER_ACTIVITY) {
            return ActivityManager.START_CANCELED;
        }
        String type = sender.type();
        return startActivity(sender.use(fillIn), type, null, null, -1, new Origin(android.os.Process.myUid(),
                HostActivityLauncher.packageName(), caller, null), client);
    }

    /** Activity.startIntentSenderForResult. */
    static int startSender(IIntentSender target, Intent fillIn, String resolvedType, IBinder resultTo, String resultWho, int requestCode) {
        HostBroadcasts.Sender own = HostBroadcasts.find(target);
        if (own != null) {
            if (own.canceled || own.type != ActivityManager.INTENT_SENDER_ACTIVITY) {
                return ActivityManager.START_CANCELED;
            }
            String type = own.type();
            return startActivity(own.use(fillIn), type, resultTo, resultWho, requestCode);
        }
        HostRemote.Peer maker = HostPeer.maker(target.asBinder());
        if (maker == null) {
            return ActivityManager.START_CANCELED;
        }
        HostPeer.Result result = waiting(resultTo, resultWho, requestCode);
        if (result != null) {
            HostPeer.expect(result, maker.process);
        }
        HostLog.record("task.startSender elsewhere request=" + requestCode);
        return HostPeer.sender(target, fillIn, resolvedType, result, clientOf(resultTo))
                ? ActivityManager.START_SUCCESS : ActivityManager.START_CANCELED;
    }

    /** What hears the result of an activity in another process for an activity here. */
    private static HostPeer.Result waiting(final IBinder resultTo, final String resultWho, final int requestCode) {
        return resultTo == null || requestCode < 0 ? null : new HostPeer.Result() {
            @Override void result(int code, Intent data) {
                HostLog.record("task.result elsewhere request=" + requestCode + " result=" + code);
                answered(resultTo, resultWho, requestCode, code, data);
            }
        };
    }

    /** Where a new activity's result goes when the starting one forwards its own (FLAG_ACTIVITY_FORWARD_RESULT). */
    private static boolean forwards(Intent intent, Record caller, int requestCode) {
        return caller != null && requestCode < 0 && (intent.getFlags() & Intent.FLAG_ACTIVITY_FORWARD_RESULT) != 0;
    }

    private static int elsewhere(HostPackage target, ActivityInfo info, Intent launch, String resolvedType, IBinder resultTo,
            String resultWho, int requestCode, Origin origin, int client) {
        if (denied(info, android.os.Process.myUid()) != null) {
            throw new SecurityException("Permission Denial: starting " + launch + " from " + HostActivityLauncher.packageName()
                    + " (uid=" + android.os.Process.myUid() + ") " + (info.exported ? "requires " + info.permission : "not exported from uid "
                    + info.applicationInfo.uid));
        }
        IBinder caller = origin != null ? origin.caller : waiting(resultTo, resultWho, requestCode);
        ComponentName from = null;
        synchronized (LOCK) {
            Record source = resultTo != null ? find(resultTo) : null;
            if (source != null) {
                from = new ComponentName(source.info.packageName, source.info.name);
            }
            if (forwards(launch, source, requestCode)) {
                if (source.answerTo != null) {
                    caller = source.answerTo;
                    source.answerTo = null;
                } else if (source.resultTo != null) {
                    caller = waiting(source.resultTo.token, source.resultWho, source.requestCode);
                    source.resultTo = null;
                }
            }
        }
        if (caller instanceof HostPeer.Result) {
            HostPeer.expect((HostPeer.Result) caller, HostPeer.ownerOf(target));
        }
        HostLog.record("task.startActivity elsewhere " + info.packageName + "/" + info.name + " request=" + requestCode);
        if (HostPeer.activity(target, launch, resolvedType, caller, from, client)) {
            return ActivityManager.START_SUCCESS;
        }
        HostPeer.answer(caller, android.app.Activity.RESULT_CANCELED, null);
        return ActivityManager.START_CANCELED;
    }

    private static int startActivity(Intent intent, String resolvedType, IBinder resultTo, String resultWho, int requestCode,
            Origin origin, int client) {
        ResolveInfo resolved = HostActivityLauncher.packages().resolveIntent(intent, resolvedType, 0, 0);
        if (resolved != null && HostDesktop.is(resolved.activityInfo) && Intent.ACTION_CHOOSER.equals(intent.getAction())) {
            // A chooser never fails on a phone: the one thing that can answer
            // it is started (an activity of the app, a file picker, or the
            // host below), else the user is told that nothing can.
            Intent chosen = HostDesktop.chosen(intent);
            ResolveInfo inner = chosen == null || Intent.ACTION_CHOOSER.equals(chosen.getAction()) ? null
                    : HostActivityLauncher.packages().resolveIntent(chosen, chosen.resolveTypeIfNeeded(
                            android.app.ActivityThread.currentApplication().getContentResolver()), 0, 0);
            HostLog.record("task.chooser " + chosen + " -> " + (inner == null || inner.activityInfo == null ? "nothing" : inner.activityInfo.name));
            if (inner != null && inner.activityInfo != null) {
                intent = new Intent(chosen).addFlags(intent.getFlags());
                resolved = inner;
            }
        }
        if (resolved == null || resolved.activityInfo == null) {
            String action = intent.getAction();
            if (action != null && action.startsWith("android.settings.") && HostDesktop.available()) {
                // Every phone has these screens, so apps open them without a
                // check; there is no such setting here, and the user is told.
                HostLog.record("task.settings " + action);
                answered(resultTo, resultWho, requestCode, HostDesktop.RESULT, null);
                // An app sends the user to its own page to allow what was denied.
                HostToast.show(HostDesktop.text(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS.equals(action)
                        ? "app-settings" : "settings"));
                return ActivityManager.START_SUCCESS;
            }
            HostLog.record("task.startActivity unresolved " + intent);
            return ActivityManager.START_INTENT_NOT_RESOLVED;
        }
        if (refuses()) {
            System.err.println("ANDRODOS_ACTIVITY_REFUSED activity=" + resolved.activityInfo.packageName + "/" + resolved.activityInfo.name + " reason=background");
            System.err.flush();
            answered(resultTo, resultWho, requestCode, android.app.Activity.RESULT_CANCELED, null);
            HostPeer.answer(origin == null ? null : origin.caller, android.app.Activity.RESULT_CANCELED, null);
            return ActivityManager.START_ABORTED;
        }
        ActivityInfo info = resolved.activityInfo;
        if (info.targetActivity != null) {
            // An alias runs its target activity, as the activity manager does.
            ActivityInfo target = HostActivityLauncher.packages().getActivityInfo(
                    new ComponentName(info.packageName, info.targetActivity), 0, 0);
            if (target != null) {
                // The intent keeps the alias's name, so ActivityThread takes the class from here.
                info = new ActivityInfo(target);
                info.targetActivity = target.name;
            }
        }
        if (HostAccountScreens.is(info)) {
            HostPackage holder = HostAccountScreens.holder(intent);
            if (holder == null) {
                HostLog.record("task.chooseAccount without accounts");
                answered(resultTo, resultWho, requestCode, android.app.Activity.RESULT_CANCELED, null);
                HostPeer.answer(origin == null ? null : origin.caller, android.app.Activity.RESULT_CANCELED, null);
                return ActivityManager.START_SUCCESS;
            }
            HostPackage there = HostPeer.elsewhere(holder.packageName);
            if (there != null) {
                return elsewhere(there, info, new Intent(intent), resolvedType, resultTo, resultWho, requestCode, origin, client);
            }
            intent = HostAccountScreens.titled(intent, info);
        }
        if (HostPackageManager.isHome(info)) {
            // The Home screen: an app goes to the background with it. Here it stays in its window.
            HostLog.record("task.home");
            answered(resultTo, resultWho, requestCode, android.app.Activity.RESULT_CANCELED, null);
            return ActivityManager.START_SUCCESS;
        }
        if (HostDesktop.is(info) && HostTextToSpeech.checks(intent)) {
            speechData(resultTo, resultWho, requestCode);
            return ActivityManager.START_SUCCESS;
        }
        if (HostDesktop.is(info)) {
            // Other apps of a phone would answer it; nothing of theirs comes back.
            answered(resultTo, resultWho, requestCode, HostDesktop.RESULT, null);
            HostDesktop.answer(new Intent(intent));
            return ActivityManager.START_SUCCESS;
        }
        if (HostPermissionRequest.is(info)) {
            final List<String> devices = HostPermissionRequest.toAsk(intent);
            if (!devices.isEmpty()) {
                ask(devices, new Intent(intent), resultTo, resultWho, requestCode);
                return ActivityManager.START_SUCCESS;
            }
        }
        Intent launch = new Intent(intent);
        launch.setComponent(new ComponentName(resolved.activityInfo.packageName, resolved.activityInfo.name));
        HostPackage target = HostPeer.elsewhere(info.packageName);
        if (target != null) {
            return elsewhere(target, info, launch, resolvedType, resultTo, resultWho, requestCode, origin, client);
        }
        boolean wanted = requestCode >= 0 || origin != null && origin.caller != null;
        synchronized (LOCK) {
            if (ended || closing) {
                return ActivityManager.START_CANCELED;
            }
            if (client != 0 && HostRemote.peer(client) == null) {
                // It ended meanwhile: gone() came before this, or finds what is added here.
                HostLog.record("task.startActivity " + info.name + " for a client that ended");
                return ActivityManager.START_CANCELED;
            }
            if (HostPermissionRequest.is(info)) {
                // A permission or role request: answered by the host, as by the
                // controller's own process on a device; no activity of it runs here.
                Record caller = resultTo != null ? find(resultTo) : null;
                Object[] answer = HostPermissionRequest.answer(intent, false);
                if (caller != null && requestCode >= 0) {
                    caller.results.add(new ResultInfo(resultWho, requestCode, (Integer) answer[0], (Intent) answer[1]));
                }
                HostLog.record("task.answered " + intent.getAction() + " request=" + requestCode);
                post();
                return ActivityManager.START_SUCCESS;
            }
            Record waits = wanted || place != Place.TASKBAR || pending.isEmpty() ? null : pending.get(pending.size() - 1);
            if (waits != null && waits.runs(info) && onTop(info, launch)) {
                HostLog.record("task.newIntent " + waits.name() + " waits");
                comesBack |= returns(origin);
                waits.newIntents.add(new ReferrerIntent(launch, HostActivityLauncher.packageName()));
                post();
                return ActivityManager.START_DELIVERED_TO_TOP;
            }
            Record there = !wanted && pending.isEmpty() ? reused(info, launch) : null;
            if (there != null) {
                boolean front = there == top();
                for (int i = stack.indexOf(there) + 1; i < stack.size(); i++) {
                    stack.get(i).finishing = true;
                }
                HostLog.record("task.newIntent " + there.name() + (front ? " front" : ""));
                comesBack |= returns(origin);
                there.client = client;  // the last that brought it to the front
                there.newIntents.add(new ReferrerIntent(launch, HostActivityLauncher.packageName()));
                post();
                return front ? ActivityManager.START_DELIVERED_TO_TOP : ActivityManager.START_TASK_TO_FRONT;
            }
            there = !wanted && pending.isEmpty() ? reordered(info, launch) : null;
            if (there != null) {
                stack.remove(there);
                stack.add(there);  // step() pauses the one that was in front first
                HostLog.record("task.reorder " + there.name());
                comesBack |= returns(origin);
                there.newIntents.add(new ReferrerIntent(launch, HostActivityLauncher.packageName()));
                post();
                return ActivityManager.START_TASK_TO_FRONT;
            }
            if (!wanted && !startsAlone(info) && isLaunch(launch)) {
                HostLog.record("task.front");
                comesBack |= returns(origin);
                post();
                return ActivityManager.START_TASK_TO_FRONT;
            }
            Record caller = resultTo != null ? find(resultTo) : null;
            Record record = new Record(info, launch, requestCode >= 0 ? caller : null, resultWho, requestCode, origin, client);
            if (forwards(launch, caller, requestCode)) {
                record.resultTo = caller.resultTo;
                record.resultWho = caller.resultWho;
                record.requestCode = caller.requestCode;
                record.answerTo = caller.answerTo;
                caller.resultTo = null;
                caller.answerTo = null;
            }
            int flags = intent.getFlags();
            if ((flags & Intent.FLAG_ACTIVITY_CLEAR_TASK) != 0 && (flags & Intent.FLAG_ACTIVITY_NEW_TASK) != 0) {
                root = launch;
                for (Record r : stack) {
                    r.finishing = true;
                }
            } else if ((flags & Intent.FLAG_ACTIVITY_CLEAR_TOP) != 0) {
                for (int i = 0; i < stack.size(); i++) {
                    if (stack.get(i).runs(info)) {
                        for (int j = i; j < stack.size(); j++) {
                            stack.get(j).finishing = true;
                        }
                        break;
                    }
                }
            }
            pending.add(record);
            comesBack |= returns(origin);
            HostLog.record("task.startActivity " + record.name() + " request=" + requestCode
                    + (record.translucent ? " translucent" : ""));
        }
        post();
        return ActivityManager.START_SUCCESS;
    }

    /**
     * The running activity that gets this intent (onNewIntent) instead of a new
     * one being created, as ActivityStarter decides by launch mode and flags:
     * how an app's notification reaches the screen it was made for.
     */
    private static Record reused(ActivityInfo info, Intent intent) {
        int flags = intent.getFlags();
        if ((flags & Intent.FLAG_ACTIVITY_CLEAR_TASK) != 0) {
            return null;
        }
        boolean one = single(info);
        boolean top = onTop(info, intent);
        boolean anywhere = one || top && (flags & Intent.FLAG_ACTIVITY_CLEAR_TOP) != 0;
        for (int i = stack.size() - 1; top && i >= 0 && (anywhere || i == stack.size() - 1); i--) {
            if (!stack.get(i).finishing && stack.get(i).runs(info)) {
                return stack.get(i);
            }
        }
        return null;
    }

    private static boolean single(ActivityInfo info) {
        return info.launchMode == ActivityInfo.LAUNCH_SINGLE_TASK || info.launchMode == ActivityInfo.LAUNCH_SINGLE_INSTANCE
                || info.launchMode == ActivityInfo.LAUNCH_SINGLE_INSTANCE_PER_TASK;
    }

    /**
     * An activity that a task holds once and that does not run is started, also by the app's launch intent: Chromium's
     * browser window ends itself for the first screens, and they ask for it again that way.
     */
    private static boolean startsAlone(ActivityInfo info) {
        if (!single(info)) {
            return false;
        }
        for (Record r : stack) {
            if (!r.finishing && r.runs(info)) {
                return false;
            }
        }
        for (Record r : pending) {
            if (r.runs(info)) {
                return false;
            }
        }
        return true;
    }

    /** Whether an activity in front gets the intent instead of another copy of it. */
    private static boolean onTop(ActivityInfo info, Intent intent) {
        return (intent.getFlags() & Intent.FLAG_ACTIVITY_CLEAR_TASK) == 0 && (single(info)
                || info.launchMode == ActivityInfo.LAUNCH_SINGLE_TOP || (intent.getFlags() & Intent.FLAG_ACTIVITY_SINGLE_TOP) != 0);
    }

    /** FLAG_ACTIVITY_REORDER_TO_FRONT: the running activity that comes to the front as it is; CLEAR_TOP goes before it. */
    private static Record reordered(ActivityInfo info, Intent intent) {
        if ((intent.getFlags() & Intent.FLAG_ACTIVITY_REORDER_TO_FRONT) == 0
                || (intent.getFlags() & (Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_CLEAR_TASK)) != 0) {
            return null;
        }
        for (int i = stack.size() - 2; i >= 0; i--) {
            if (!stack.get(i).finishing && stack.get(i).runs(info)) {
                return stack.get(i);
            }
        }
        return null;
    }

    /** The intent that started the app, again (getLaunchIntentForPackage): a phone only brings the app to the front. */
    private static boolean isLaunch(Intent intent) {
        if (root == null || top() == null || (intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) == 0
                || (intent.getFlags() & (Intent.FLAG_ACTIVITY_CLEAR_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP)) != 0) {
            return false;
        }
        for (Record r : stack) {
            if (!r.finishing) {
                return new Intent(intent).setPackage(null).filterEquals(new Intent(root).setPackage(null));
            }
        }
        return false;
    }

    /** A permission request the user decides (HostDeviceAccess): one question per device, then the result. */
    private static void ask(final List<String> devices, final Intent intent, final IBinder resultTo, final String resultWho,
            final int requestCode) {
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                for (String device : devices) {
                    HostPermissionRequest.ask(device);
                }
                Object[] answer = HostPermissionRequest.answer(intent, true);
                HostLog.record("task.answered " + intent.getAction() + " request=" + requestCode);
                answered(resultTo, resultWho, requestCode, (Integer) answer[0], (Intent) answer[1]);
            }
        }, "AndroDos permission");
        thread.setDaemon(true);
        thread.start();
    }

    /** The check of the text to speech data: which languages there are voices for. */
    private static void speechData(final IBinder resultTo, final String resultWho, final int requestCode) {
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                Object[] answer = HostTextToSpeech.checked();
                answered(resultTo, resultWho, requestCode, (Integer) answer[0], (Intent) answer[1]);
            }
        }, "AndroDos voices");
        thread.setDaemon(true);
        thread.start();
    }

    /** The result of a request the host answered itself, for the activity that made it. */
    private static void answered(IBinder resultTo, String resultWho, int requestCode, int code, Intent data) {
        synchronized (LOCK) {
            Record caller = resultTo != null ? find(resultTo) : null;
            if (caller != null && requestCode >= 0) {
                caller.results.add(new ResultInfo(resultWho, requestCode, code, data));
            }
        }
        post();
    }

    /** The activity in front, when it is resumed (main thread). */
    static android.app.Activity front() {
        IBinder token;
        synchronized (LOCK) {
            Record top = top();
            token = top == null || top.finishing || top.state != State.RESUMED ? null : top.token;
        }
        return token == null ? null : ActivityThread.currentActivityThread().getActivity(token);
    }

    /** IActivityClientController.finishActivity: a result goes to the caller when it resumes. */
    static boolean finish(IBinder token, int resultCode, Intent data) {
        synchronized (LOCK) {
            Record r = find(token);
            if (r == null || r.finishing) {
                return r != null;
            }
            r.finishing = true;
            if (r.resultTo != null && stack.contains(r.resultTo)) {
                r.resultTo.results.add(new ResultInfo(r.resultWho, r.requestCode, resultCode, data));
            }
            r.answer(resultCode, data);
            HostLog.record("task.finish " + r.name() + " result=" + resultCode);
        }
        post();
        return true;
    }

    /** Finishes one activity (under LOCK) with a result for what waits for it. */
    private static void end(Record r, int resultCode, Intent data) {
        if (r.finishing) {
            return;
        }
        r.finishing = true;
        if (r.resultTo != null && stack.contains(r.resultTo)) {
            r.resultTo.results.add(new ResultInfo(r.resultWho, r.requestCode, resultCode, data));
        }
        r.answer(resultCode, data);
        HostLog.record("task.finish " + r.name() + " result=" + resultCode);
    }

    /** Activity.finishAffinity: this activity and those directly below it of the same task affinity. */
    static boolean finishAffinity(IBinder token) {
        synchronized (LOCK) {
            Record r = find(token);
            if (r == null) {
                return false;
            }
            for (int i = stack.indexOf(r); i >= 0 && java.util.Objects.equals(stack.get(i).info.taskAffinity, r.info.taskAffinity); i--) {
                end(stack.get(i), android.app.Activity.RESULT_CANCELED, null);
            }
        }
        post();
        return true;
    }

    /** Activity.finishActivity(requestCode): what this activity started with it. */
    static void finishStarted(IBinder token, String resultWho, int requestCode) {
        synchronized (LOCK) {
            Record caller = find(token);
            for (Record r : stack) {
                if (caller != null && r.resultTo == caller && r.requestCode == requestCode && java.util.Objects.equals(r.resultWho, resultWho)) {
                    end(r, android.app.Activity.RESULT_CANCELED, null);
                }
            }
        }
        post();
    }

    /**
     * Activity.finishAndRemoveTask from the root activity: everything in the
     * task ends. What the app starts next still runs (an app that restarts
     * itself does it this way), so the task is not closed as by the user.
     */
    static boolean finishAll() {
        synchronized (LOCK) {
            for (int i = stack.size() - 1; i >= 0; i--) {
                end(stack.get(i), android.app.Activity.RESULT_CANCELED, null);
            }
        }
        post();
        return true;
    }

    /**
     * Activity.navigateUpTo (the arrow in an app bar), as Task.navigateUpTo:
     * what is above the parent finishes, and the parent gets the intent, or
     * is made again when it does not take new ones. False when the parent is
     * not in the task.
     */
    static boolean navigateUp(IBinder token, Intent destination, int resultCode, Intent data) {
        Intent again = null;
        synchronized (LOCK) {
            Record r = find(token);
            ComponentName to = destination == null ? null : destination.getComponent();
            Record parent = null;
            for (int i = r == null || to == null ? -1 : stack.indexOf(r) - 1; i >= 0 && parent == null; i--) {
                Record candidate = stack.get(i);
                if (!candidate.finishing && candidate.info.packageName.equals(to.getPackageName()) && candidate.info.name.equals(to.getClassName())) {
                    parent = candidate;
                }
            }
            if (parent == null) {
                return false;
            }
            for (int i = stack.indexOf(r); i > stack.indexOf(parent); i--) {
                end(stack.get(i), resultCode, data);
                resultCode = android.app.Activity.RESULT_CANCELED;
                data = null;
            }
            int mode = parent.info.launchMode;
            if (mode != ActivityInfo.LAUNCH_MULTIPLE || (destination.getFlags() & Intent.FLAG_ACTIVITY_CLEAR_TOP) != 0) {
                parent.newIntents.add(new ReferrerIntent(new Intent(destination), HostActivityLauncher.packageName()));
            } else {
                end(parent, android.app.Activity.RESULT_CANCELED, null);
                again = new Intent(destination);
                pending.add(new Record(parent.info, again, null, null, -1, null, parent.client));
            }
            HostLog.record("task.navigateUp " + parent.name() + (again != null ? " again" : ""));
        }
        post();
        return true;
    }

    static boolean isTop(IBinder token) {
        synchronized (LOCK) {
            Record top = top();
            return top != null && top.token == token;
        }
    }

    /** What ActivityManager says of the task (getAppTasks, getRunningTasks, getRecentTasks); false when there is none. */
    static boolean describe(android.app.TaskInfo info) {
        synchronized (LOCK) {
            if (stack.isEmpty() || ended) {
                return false;
            }
            Record top = top();
            Record bottom = stack.get(0);
            info.userId = 0;
            info.taskId = TASK_ID;
            info.effectiveUid = android.os.Process.myUid();
            info.isRunning = true;
            info.baseIntent = new Intent(root != null ? root : bottom.intent);
            info.baseActivity = component(bottom);
            info.realActivity = component(bottom);
            info.topActivity = component(top);
            info.topActivityInfo = top.info;
            info.numActivities = stack.size();
            info.lastActiveTime = SystemClock.elapsedRealtime();
            info.isFocused = place == Place.SCREEN;
            info.isVisible = place == Place.SCREEN;
            info.isVisibleRequested = place == Place.SCREEN;
            info.configuration.setTo(HostActivityLauncher.currentConfiguration());
            info.taskDescription = new ActivityManager.TaskDescription();
            return true;
        }
    }

    private static ComponentName component(Record r) {
        return new ComponentName(r.info.packageName, r.info.name);
    }

    /** The desktop closed the app's window: the whole task finishes. */
    static void closeAll() {
        synchronized (LOCK) {
            if (ended || closing) {
                return;
            }
            closing = true;
            for (Record r : pending) {
                r.answer(android.app.Activity.RESULT_CANCELED, null);
            }
            pending.clear();
            for (Record r : stack) {
                r.finishing = true;
            }
            HostLog.record("task.closeAll " + stack.size());
        }
        post();
    }

    /**
     * The app threw on its main thread while its last activities ended, after
     * the user had closed its window: nothing of it is seen any more. Android
     * shows no message for an app in the background either; its process ends,
     * and so does this one. False: the exception ends the run as a failure.
     */
    static boolean endAfterFailure() {
        synchronized (LOCK) {
            if (ended || !closing || HostRemote.user() != 0) {
                return false;
            }
            for (Record r : stack) {
                if (!r.finishing) {
                    return false;  // started meanwhile, and still to be seen
                }
            }
            if (!pending.isEmpty()) {
                return false;
            }
            ended = true;
            HostLog.record("task.endAfterFailure " + stack.size());
            return true;
        }
    }

    /** The user closed the task (closeAll), or its last activity was destroyed. */
    static boolean closedOrEnded() {
        synchronized (LOCK) {
            return closing || ended;
        }
    }

    static int taskFor(IBinder token, boolean onlyRoot) {
        synchronized (LOCK) {
            Record r = find(token);
            if (r == null) {
                return -1;
            }
            return !onlyRoot || stack.get(0) == r ? TASK_ID : -1;
        }
    }

    static ComponentName callingActivity(IBinder token) {
        synchronized (LOCK) {
            Record r = find(token);
            if (r != null && r.origin != null) {
                return r.origin.caller != null ? r.origin.from : null;
            }
            return r != null && r.resultTo != null
                    ? new ComponentName(r.resultTo.info.packageName, r.resultTo.info.name) : null;
        }
    }

    static int launchedFromUid(IBinder token) {
        synchronized (LOCK) {
            Record r = find(token);
            return r == null ? android.os.Process.INVALID_UID : r.origin != null ? r.origin.uid : android.os.Process.myUid();
        }
    }

    static String launchedFromPackage(IBinder token) {
        synchronized (LOCK) {
            Record r = find(token);
            return r == null ? null : r.origin != null ? r.origin.packageName : HostActivityLauncher.packageName();
        }
    }

    static String callingPackage(IBinder token) {
        synchronized (LOCK) {
            Record r = find(token);
            if (r != null && r.origin != null) {
                return r.origin.caller != null ? r.origin.packageName : null;
            }
        }
        ComponentName caller = callingActivity(token);
        return caller != null ? caller.getPackageName() : null;
    }

    /** Lifecycle reports from the app (HostActivityClientController). */
    static void reported(String what, IBinder token) {
        android.accounts.AccountAuthenticatorResponse request = null;
        synchronized (LOCK) {
            Record r = find(token);
            if (r == null) {
                HostLog.record("task.report " + what + " for an unknown token");
                return;
            }
            switch (what) {
                case "resumed":
                    r.state = State.RESUMED;
                    unpark(r);
                    break;
                case "paused": r.state = State.PAUSED; break;
                case "stopped": r.state = State.STOPPED; break;
                case "destroyed":
                    r.state = State.DESTROYED;
                    stack.remove(r);
                    r.answer(android.app.Activity.RESULT_CANCELED, null);  // it ended without finish()
                    if (closing) {
                        request = r.request();
                    }
                    break;
                default: return;
            }
            HostLog.record("task." + what + " " + r.name());
        }
        if (request != null) {
            request.onError(android.accounts.AccountManager.ERROR_CODE_CANCELED, "canceled");
        }
        post();
    }

    static boolean ended() {
        synchronized (LOCK) {
            return ended;
        }
    }

    /**
     * The task's desktop window was minimised, or is shown again: the task
     * went behind the Home screen, or came back (art/framework/WINDOW-HOST.md
     * "Minimising"). The window says so (HostWindowSession.desktopAway), for
     * every way there is to minimise one. A hidden task has none to minimise.
     */
    static void inBack(boolean now) {
        synchronized (LOCK) {
            if (place == Place.HIDDEN || (place == Place.TASKBAR) == now || !HostActivityLauncher.interactive()) {
                return;
            }
            if (now) {
                left(Place.TASKBAR, true);
            } else {
                place = Place.SCREEN;
            }
            HostLog.record("task." + (now ? "back" : "front"));
        }
        post();
        if (!now) {
            HostNotifications.onScreen();
        }
    }

    /** Whether the user is in the app's window now (from any thread). */
    static boolean used() {
        try {
            android.app.Activity front = inBack() ? null : front();
            return front != null && front.hasWindowFocus();
        } catch (RuntimeException e) {  // the main thread is starting or ending one
            HostLog.record("task.used " + e);
            return false;
        }
    }

    /** Not on the screen: minimised or hidden. */
    static boolean inBack() {
        synchronized (LOCK) {
            return place != Place.SCREEN;
        }
    }

    static boolean hidden() {
        synchronized (LOCK) {
            return place == Place.HIDDEN;
        }
    }

    /** Whether it is hidden since the {@code leaving}th time that it left the screen. */
    static boolean hiddenSince(int leaving) {
        synchronized (LOCK) {
            return place == Place.HIDDEN && leavings == leaving;
        }
    }

    /** Under LOCK. Hidden while it was minimised, only the place changes: the activities are told nothing. */
    private static void left(Place to, boolean byUser) {
        if (place == Place.SCREEN) {
            leavings++;
            userLeaves = byUser;
        }
        place = to;
        comesBack = false;
        // The user pressed Home: no grace. An app that goes itself has it.
        asked = byUser ? Long.MIN_VALUE / 2 : SystemClock.uptimeMillis();
    }

    /** Activity.moveTaskToBack: the app's window leaves the screen for the taskbar. */
    static void moveToBack() {
        synchronized (LOCK) {
            comesBack = false;
            if (place == Place.HIDDEN) {
                return;
            }
            if (place == Place.SCREEN) {
                left(Place.TASKBAR, false);  // no onUserLeaveHint: the app decided
                HostLog.record("task.moveToBack");
            }
        }
        HostWindowSession.minimize(true);
        post();
    }

    /** The user closed the window of an app that goes on ({@link HostBackground}), also of a minimised one. */
    static void hide() {
        synchronized (LOCK) {
            left(Place.HIDDEN, true);
            HostLog.record("task.hide activities=" + stack.size());
        }
        post();
    }

    /**
     * The user opened the hidden app again: the top activity resumes; when
     * none is left the launcher activity starts anew.
     */
    static void show() {
        synchronized (LOCK) {
            place = Place.SCREEN;
            comesBack = false;
            boolean left = !pending.isEmpty();
            for (Record r : stack) {
                left |= !r.finishing;
            }
            if (!left && !closing && !ended) {
                Intent again = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
                        .setComponent(new ComponentName(first.packageName, first.name)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                root = again;
                pending.add(new Record(first, again, null, null, -1, null, 0));
            }
            HostLog.record("task.show activities=" + stack.size());
        }
        post();
        HostNotifications.onScreen();
    }

    /** The user asked for the app (its icon, one of its notifications): what it opens now may come to the screen. */
    static void asked() {
        synchronized (LOCK) {
            asked = SystemClock.uptimeMillis();
        }
    }

    /**
     * Whether an activity started now is refused: the app is hidden, and its
     * user did not just ask for it. If the user did, the app comes back.
     */
    private static boolean refuses() {
        synchronized (LOCK) {
            if (place != Place.HIDDEN) {
                return false;
            }
            if (SystemClock.uptimeMillis() - asked > GRACE_MILLIS) {
                return true;
            }
        }
        HostBackground.bring();
        return false;
    }

    /**
     * Whether what is started now brings a minimised task back (under LOCK).
     * Else it waits in the task until the user does, as Android keeps it for
     * an app that is on the Recents screen. Another process has a window on
     * the screen when it starts something here.
     */
    private static boolean returns(Origin origin) {
        return place == Place.TASKBAR && (origin != null || HostRemote.user() != 0
                || SystemClock.uptimeMillis() - asked <= GRACE_MILLIS);
    }

    /** Whether the activity's desktop window stays while it is stopped. */
    static boolean parked(IBinder token) {
        synchronized (LOCK) {
            Record r = find(token);
            return r != null && r.parked;
        }
    }

    /** A window's first frame is there: a task that is in the back has a taskbar button now. */
    static void drawn() {
        if (inBack()) {
            post();
        }
    }

    /**
     * The next transition of a task that left the screen: what was visible of
     * it pauses, then stops, from the top; true when every activity is
     * stopped. One the user must not return to (noHistory) ends then, but
     * stays in the taskbar: its window is what the user opens the app with.
     */
    private static boolean leave(List<ClientTransactionItem> items) {
        for (int i = stack.size() - 1; i >= 0; i--) {
            Record r = stack.get(i);
            if (place == Place.HIDDEN && (r.state == State.PAUSED || r.state == State.STOPPED) && noHistory(r)) {
                end(r, android.app.Activity.RESULT_CANCELED, null);
            }
            if (r.state == State.RESUMED) {
                r.state = State.PAUSING;
                items.add(new PauseActivityItem(r.token, r.finishing, userLeaves, false, false));
            } else if (r.finishing && (r.state == State.PAUSED || r.state == State.STOPPED)) {
                r.state = State.DESTROYING;
                items.add(new DestroyActivityItem(r.token, true));
            } else if (r.state == State.PAUSED) {
                r.state = State.STOPPING;
                r.parked = true;
                items.add(new StopActivityItem(r.token));
            } else if (r.state == State.STOPPED) {
                continue;
            }
            return false;  // its report comes, and the next step with it
        }
        return true;
    }

    /** It is seen again, or behind another activity: what changed meanwhile reaches it. Under LOCK. */
    private static void unpark(final Record r) {
        r.parked = false;
        if (r.missed != 0) {
            final int changes = r.missed;
            r.missed = 0;
            HostActivityLauncher.post(new Runnable() {
                @Override public void run() {
                    configurationChanged(changes, HostActivityLauncher.currentConfiguration(), r);
                }
            });
        }
    }

    private static void post() {
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                step();
            }
        });
    }

    /** One decision per call; each transaction's report posts the next step. */
    private static void step() {
        List<ClientTransactionItem> items = new ArrayList<>();
        List<IBinder> covered = new ArrayList<>();
        boolean again = false;
        boolean stopped = false;
        boolean show;
        int leaving;
        boolean hidden;
        synchronized (LOCK) {
            show = comesBack && place == Place.TASKBAR;
            comesBack = false;
            if (show) {
                place = Place.SCREEN;
            }
        }
        if (show) {
            HostLog.record("task.comesBack");
            HostWindowSession.minimize(false);
        }
        boolean window = HostWindowSession.drawn();
        synchronized (LOCK) {
            if (ended) {
                return;
            }
            leaving = leavings;
            hidden = place == Place.HIDDEN;
            Record top = top();
            for (int i = 0; i < stack.size() - 1; i++) {
                // Reordered: what was in front pauses before the new top resumes.
                Record r = stack.get(i);
                if (r.state == State.PAUSING) {
                    return;
                }
                if (r.state == State.RESUMED && items.isEmpty()) {
                    r.state = State.PAUSING;
                    items.add(new PauseActivityItem(r.token, r.finishing, true, false, false));
                }
            }
            boolean busy = top != null && (top.state == State.LAUNCHING || top.state == State.PAUSING
                    || top.state == State.DESTROYING || top.state == State.STOPPING);
            if (busy) {
                return;
            }
            if (!items.isEmpty()) {
                // The pause above goes first.
            } else if (!closing && (hidden || place == Place.TASKBAR && window && top != null && !top.finishing)) {
                // What was started meanwhile waits. (A minimised task without a
                // window goes on until it has one: the user gets it back there.)
                stopped = leave(items);
            } else if (!pending.isEmpty()) {
                if (top != null && top.state == State.RESUMED) {
                    // The user leaves the top activity for the new one.
                    top.state = State.PAUSING;
                    items.add(new PauseActivityItem(top.token, top.finishing, true, false, false));
                } else {
                    Record next = pending.remove(0);
                    stack.add(next);
                    next.launched = true;
                    items.add(launch(next));
                    items.add(new ResumeActivityItem(next.token, true, false));
                }
            } else if (top != null && top.finishing) {
                if (top.state == State.RESUMED) {
                    top.state = State.PAUSING;
                    items.add(new PauseActivityItem(top.token, true, false, false, false));
                } else {
                    // Paused or stopped: destroy it; the one below resumes next.
                    top.state = State.DESTROYING;
                    items.add(new DestroyActivityItem(top.token, true));
                }
            } else if (top != null && top.state != State.RESUMED) {
                // Uncovered: resume, delivering results first.
                top.state = State.LAUNCHING;
                if (!top.results.isEmpty()) {
                    items.add(new ActivityResultItem(top.token, new ArrayList<>(top.results)));
                    top.results.clear();
                }
                newIntents(top, items);
                items.add(new ResumeActivityItem(top.token, false, false));
            } else if (top != null && !(top.results.isEmpty() && top.newIntents.isEmpty())) {
                // A result for the resumed top (a request the host answered) or
                // a new intent for it: ActivityThread pauses it, delivers and
                // resumes it, as on a device.
                if (!top.results.isEmpty()) {
                    items.add(new ActivityResultItem(top.token, new ArrayList<>(top.results)));
                    top.results.clear();
                }
                newIntents(top, items);
                again = true;
            } else if (top != null) {
                // The top is resumed: below it, finished activities are
                // destroyed, covered ones stop, and one that stopped with the
                // task and is seen again starts.
                boolean hides = !top.translucent;
                for (int i = stack.size() - 2; i >= 0 && items.isEmpty(); i--) {
                    Record r = stack.get(i);
                    if (r.finishing && (r.state == State.PAUSED || r.state == State.STOPPED)) {
                        r.state = State.DESTROYING;
                        items.add(new DestroyActivityItem(r.token, true));
                        again = true;
                    } else if (hides && r.state == State.PAUSED && noHistory(r)) {
                        r.finishing = true;  // as ActivityRecord.stopIfPossible ends one the user must not return to
                        r.answer(android.app.Activity.RESULT_CANCELED, null);
                        r.state = State.DESTROYING;
                        items.add(new DestroyActivityItem(r.token, true));
                        again = true;
                    } else if (hides && r.state == State.PAUSED) {
                        r.state = State.STOPPING;
                        items.add(new StopActivityItem(r.token));
                    } else if ((r.parked || !hides && !r.finishing) && r.state == State.STOPPED) {
                        unpark(r);
                        if (hides) {
                            covered.add(r.token);
                        } else {
                            r.state = State.PAUSED;
                            items.add(new StartActivityItem(r.token, null));
                            again = true;
                        }
                    }
                    if (!r.translucent) {
                        hides = true;
                    }
                }
            } else if (top == null && HostRemote.user() != 0) {
                closing = false;  // the user closed what others had started; the process stays
                root = null;
            } else if (top == null && (closing || stackDrained())) {
                ended = true;
                HostLog.record("task.ended");
            }
        }
        for (IBinder token : covered) {
            HostWindowSession.leave(token);
        }
        if (stopped) {
            HostBackground.stopped(leaving, hidden);
        }
        if (items.isEmpty()) {
            if (ended()) {
                HostBackground.ending();
                HostActivityLauncher.taskEnded();
            }
            return;
        }
        HostActivityLauncher.scheduleItems(items.toArray(new ClientTransactionItem[0]));
        if (again) {
            post();
        }
    }

    private static boolean noHistory(Record r) {
        return (r.info.flags & ActivityInfo.FLAG_NO_HISTORY) != 0 || (r.intent.getFlags() & Intent.FLAG_ACTIVITY_NO_HISTORY) != 0;
    }

    private static void newIntents(Record r, List<ClientTransactionItem> items) {
        if (!r.newIntents.isEmpty()) {
            items.add(new NewIntentItem(r.token, new ArrayList<>(r.newIntents), true));
            r.newIntents.clear();
        }
    }

    private static boolean stackDrained() {
        return stack.isEmpty() && pending.isEmpty();
    }

    /**
     * The display density changed (HostActivityLauncher.densityChanged): as
     * ActivityRecord.ensureActivityConfiguration does, each activity that
     * does not handle every changed field (android:configChanges) is
     * relaunched, ending in the lifecycle state it is in (its window kept:
     * the Win32 window is the display); one that handles them gets the new
     * configuration (onConfigurationChanged). An activity in a transition
     * gets the new configuration when it next launches or relaunches.
     */
    static void configurationChanged(int changes, Configuration config) {
        configurationChanged(changes, config, null);
    }

    private static void configurationChanged(int changes, Configuration config, Record only) {
        List<ClientTransactionItem[]> transactions = new ArrayList<>();
        synchronized (LOCK) {
            if (ended) {
                return;
            }
            for (Record r : stack) {
                if (only != null && r != only) {
                    continue;
                }
                if (r.parked) {
                    // Relaunched now it would lose the window it comes back in.
                    r.missed |= changes;
                    continue;
                }
                if (!r.launched || r.finishing
                        || (r.state != State.RESUMED && r.state != State.PAUSED && r.state != State.STOPPED)) {
                    continue;
                }
                boolean relaunch = (changes & ~r.info.getRealConfigChanged()) != 0;
                HostLog.record("task.configuration " + r.name() + (relaunch ? " relaunch" : " changed")
                        + " changes=0x" + Integer.toHexString(changes));
                if (!relaunch) {
                    transactions.add(new ClientTransactionItem[] {new ActivityConfigurationChangeItem(r.token,
                            new Configuration(config), HostActivityLauncher.activityWindowInfo())});
                    continue;
                }
                ClientTransactionItem state = r.state == State.RESUMED ? new ResumeActivityItem(r.token, false, false)
                        : r.state == State.PAUSED ? new PauseActivityItem(r.token, false, false, true, false)
                        : new StopActivityItem(r.token);
                transactions.add(new ClientTransactionItem[] {new ActivityRelaunchItem(r.token, null, null, changes,
                        new MergedConfiguration(new Configuration(config), new Configuration()), true,
                        HostActivityLauncher.activityWindowInfo()), state});
            }
        }
        for (ClientTransactionItem[] items : transactions) {
            HostActivityLauncher.scheduleItems(items);
        }
    }

    private static LaunchActivityItem launch(Record r) {
        Configuration config = HostActivityLauncher.currentConfiguration();
        ActivityWindowInfo window = HostActivityLauncher.activityWindowInfo();
        if (r.info.packageName.equals(HostActivityLauncher.packageName())) {
            r.info.applicationInfo = HostActivityLauncher.packages().applicationInfo(0);
        }
        HostLog.record("task.launch " + r.name());
        return new LaunchActivityItem(r.token, r.intent, ++idents, r.info, config, new Configuration(), 0, null,
                null, ActivityManager.PROCESS_STATE_TOP, null, null, null, null, null, true, null, new Binder(),
                HostActivityLauncher.activityClient(), new Binder(), false, null, new Binder(), window);
    }
}
