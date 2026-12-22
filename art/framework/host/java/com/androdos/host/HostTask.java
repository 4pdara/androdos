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
import android.app.servertransaction.StopActivityItem;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.content.res.TypedArray;
import android.graphics.Rect;
import android.os.Binder;
import android.os.IBinder;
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
 */
final class HostTask {
    static final int TASK_ID = 1;
    private static final Object LOCK = new Object();
    private static final List<Record> stack = new ArrayList<>();
    private static final List<Record> pending = new ArrayList<>();
    private static Intent root;  // what started the task, also when that activity is gone
    private static int idents;
    private static boolean closing;
    private static boolean ended;

    private enum State { LAUNCHING, RESUMED, PAUSING, PAUSED, STOPPING, STOPPED, DESTROYING, DESTROYED }

    private static final class Record {
        final IBinder token = new HostActivityToken();
        final ActivityInfo info;
        final Intent intent;
        final Record resultTo;
        final String resultWho;
        final int requestCode;
        final boolean translucent;
        final List<ResultInfo> results = new ArrayList<>();
        final List<ReferrerIntent> newIntents = new ArrayList<>();
        State state = State.LAUNCHING;
        boolean finishing;
        boolean launched;

        Record(ActivityInfo info, Intent intent, Record resultTo, String resultWho, int requestCode) {
            this.info = info;
            this.intent = intent;
            this.resultTo = resultTo;
            this.resultWho = resultWho;
            this.requestCode = requestCode;
            this.translucent = translucent(info);
        }

        String name() {
            return info.name.substring(info.name.lastIndexOf('.') + 1);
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
            Resources resources = ActivityThread.currentApplication().getResources();
            Resources.Theme theme = resources.newTheme();
            theme.applyStyle(info.getThemeResource(), true);
            TypedArray a = theme.obtainStyledAttributes(com.android.internal.R.styleable.Window);
            try {
                return ActivityInfo.isTranslucentOrFloating(a);
            } finally {
                a.recycle();
            }
        } catch (RuntimeException e) {
            HostLog.record("task.translucent " + info.name + " " + e);
            return false;
        }
    }

    /** The launcher activity, after bindApplication. */
    static void start(ActivityInfo launcher, Intent intent) {
        synchronized (LOCK) {
            root = intent;
            pending.add(new Record(launcher, intent, null, null, -1));
        }
        post();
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
        ActivityInfo info = resolved.activityInfo;
        if (info.targetActivity != null) {
            // An alias runs its target activity, as the activity manager does.
            ActivityInfo target = HostActivityLauncher.packages().getActivityInfo(
                    new ComponentName(info.packageName, info.targetActivity), 0, 0);
            if (target != null) {
                info = target;
            }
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
        synchronized (LOCK) {
            if (ended || closing) {
                return ActivityManager.START_CANCELED;
            }
            if (HostPermissionRequest.is(info)) {
                // A permission or role request: answered by the host, as by the
                // controller's own process on a device; no activity of it runs here.
                Record caller = resultTo != null ? find(resultTo) : null;
                Object[] answer = HostPermissionRequest.answer(intent);
                if (caller != null && requestCode >= 0) {
                    caller.results.add(new ResultInfo(resultWho, requestCode, (Integer) answer[0], (Intent) answer[1]));
                }
                HostLog.record("task.answered " + intent.getAction() + " request=" + requestCode);
                post();
                return ActivityManager.START_SUCCESS;
            }
            Record there = requestCode < 0 && pending.isEmpty() ? reused(info, launch) : null;
            if (there != null) {
                boolean front = there == top();
                for (int i = stack.indexOf(there) + 1; i < stack.size(); i++) {
                    stack.get(i).finishing = true;
                }
                HostLog.record("task.newIntent " + there.name() + (front ? " front" : ""));
                there.newIntents.add(new ReferrerIntent(launch, HostActivityLauncher.packageName()));
                post();
                return front ? ActivityManager.START_DELIVERED_TO_TOP : ActivityManager.START_TASK_TO_FRONT;
            }
            if (requestCode < 0 && isLaunch(launch)) {
                HostLog.record("task.front");
                return ActivityManager.START_TASK_TO_FRONT;
            }
            Record caller = resultTo != null ? find(resultTo) : null;
            Record record = new Record(info, launch, requestCode >= 0 ? caller : null, resultWho, requestCode);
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
        boolean one = info.launchMode == ActivityInfo.LAUNCH_SINGLE_TASK || info.launchMode == ActivityInfo.LAUNCH_SINGLE_INSTANCE
                || info.launchMode == ActivityInfo.LAUNCH_SINGLE_INSTANCE_PER_TASK;
        boolean top = one || info.launchMode == ActivityInfo.LAUNCH_SINGLE_TOP || (flags & Intent.FLAG_ACTIVITY_SINGLE_TOP) != 0;
        boolean anywhere = one || top && (flags & Intent.FLAG_ACTIVITY_CLEAR_TOP) != 0;
        for (int i = stack.size() - 1; top && i >= 0 && (anywhere || i == stack.size() - 1); i--) {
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
                Object[] answer = HostPermissionRequest.answer(intent);
                HostLog.record("task.answered " + intent.getAction() + " request=" + requestCode);
                answered(resultTo, resultWho, requestCode, (Integer) answer[0], (Intent) answer[1]);
            }
        }, "AndroDos permission");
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
            HostLog.record("task.finish " + r.name() + " result=" + resultCode);
        }
        post();
        return true;
    }

    /** The desktop closed the app's window: the whole task finishes. */
    static void closeAll() {
        synchronized (LOCK) {
            if (ended || closing) {
                return;
            }
            closing = true;
            pending.clear();
            for (Record r : stack) {
                r.finishing = true;
            }
            HostLog.record("task.closeAll " + stack.size());
        }
        post();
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
            return r != null && r.resultTo != null
                    ? new ComponentName(r.resultTo.info.packageName, r.resultTo.info.name) : null;
        }
    }

    static String callingPackage(IBinder token) {
        ComponentName caller = callingActivity(token);
        return caller != null ? caller.getPackageName() : null;
    }

    /** Lifecycle reports from the app (HostActivityClientController). */
    static void reported(String what, IBinder token) {
        synchronized (LOCK) {
            Record r = find(token);
            if (r == null) {
                HostLog.record("task.report " + what + " for an unknown token");
                return;
            }
            switch (what) {
                case "resumed": r.state = State.RESUMED; break;
                case "paused": r.state = State.PAUSED; break;
                case "stopped": r.state = State.STOPPED; break;
                case "destroyed": r.state = State.DESTROYED; stack.remove(r); break;
                default: return;
            }
            HostLog.record("task." + what + " " + r.name());
        }
        post();
    }

    static boolean ended() {
        synchronized (LOCK) {
            return ended;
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
        boolean again = false;
        synchronized (LOCK) {
            if (ended) {
                return;
            }
            Record top = top();
            boolean busy = top != null && (top.state == State.LAUNCHING || top.state == State.PAUSING
                    || top.state == State.DESTROYING || top.state == State.STOPPING && top.finishing);
            if (busy) {
                return;
            }
            if (!pending.isEmpty()) {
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
                // destroyed and covered ones stop.
                boolean covered = !top.translucent;
                for (int i = stack.size() - 2; i >= 0 && items.isEmpty(); i--) {
                    Record r = stack.get(i);
                    if (r.finishing && (r.state == State.PAUSED || r.state == State.STOPPED)) {
                        r.state = State.DESTROYING;
                        items.add(new DestroyActivityItem(r.token, true));
                        again = true;
                    } else if (covered && r.state == State.PAUSED) {
                        r.state = State.STOPPING;
                        items.add(new StopActivityItem(r.token));
                    }
                    if (!r.translucent) {
                        covered = true;
                    }
                }
            } else if (top == null && (closing || stackDrained())) {
                ended = true;
                HostLog.record("task.ended");
            }
        }
        if (items.isEmpty()) {
            if (ended()) {
                HostActivityLauncher.taskEnded();
            }
            return;
        }
        HostActivityLauncher.scheduleItems(items.toArray(new ClientTransactionItem[0]));
        if (again) {
            post();
        }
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
        List<ClientTransactionItem[]> transactions = new ArrayList<>();
        synchronized (LOCK) {
            if (ended) {
                return;
            }
            for (Record r : stack) {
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
        r.info.applicationInfo = HostActivityLauncher.packages().applicationInfo(0);
        HostLog.record("task.launch " + r.name());
        return new LaunchActivityItem(r.token, r.intent, ++idents, r.info, config, new Configuration(), 0, null,
                null, ActivityManager.PROCESS_STATE_TOP, null, null, null, null, null, true, null, new Binder(),
                HostActivityLauncher.activityClient(), new Binder(), false, null, new Binder(), window);
    }
}
