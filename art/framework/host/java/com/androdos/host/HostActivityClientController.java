// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IActivityClientController;
import android.content.ComponentName;
import android.content.Intent;
import android.content.res.Configuration;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.PersistableBundle;

/**
 * Receives the lifecycle reports the original {@code ActivityThread} sends after
 * each transaction ({@code activityResumed}, {@code activityPaused}, ...). On a
 * phone these go to {@code ActivityTaskManagerService}; here they drive
 * {@link HostActivityLauncher} to the next lifecycle step.
 */
final class HostActivityClientController extends IActivityClientController.Default {
    static final String DESCRIPTOR = "android.app.IActivityClientController";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostActivityClientController() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public void activityIdle(IBinder token, Configuration config, boolean stopProfiling) {
        HostLog.record("client.activityIdle");
        report("idle", token);
    }

    @Override
    public void activityResumed(IBinder token, boolean handleSplashScreenExit) {
        HostLog.record("client.activityResumed");
        report("resumed", token);
    }

    @Override
    public void activityTopResumedStateLost() {
        HostLog.record("client.activityTopResumedStateLost");
    }

    @Override
    public void activityPaused(IBinder token) {
        HostLog.record("client.activityPaused");
        report("paused", token);
    }

    @Override
    public void activityStopped(IBinder token, Bundle state, PersistableBundle persistentState,
            CharSequence description) {
        HostLog.record("client.activityStopped");
        report("stopped", token);
    }

    /** Activity.setTaskDescription: a label names the activity's window (HostWindowSession). */
    @Override
    public void setTaskDescription(IBinder token, android.app.ActivityManager.TaskDescription values) {
        HostLog.record("client.setTaskDescription");
        HostWindowSession.taskDescriptionChanged(token, values != null ? values.getLabel() : null);
    }

    @Override
    public void activityDestroyed(IBinder token) {
        HostLog.record("client.activityDestroyed");
        synchronized (ORIENTATIONS) {
            ORIENTATIONS.remove(token);
        }
        report("destroyed", token);
    }

    // Orientations activities asked for with Activity.setRequestedOrientation, by token.
    private static final java.util.Map<IBinder, Integer> ORIENTATIONS = new java.util.HashMap<>();

    /**
     * Activity.setRequestedOrientation: kept for the activity, as ActivityRecord
     * keeps it. The AndroDos display does not rotate (art/framework/WINDOW-HOST.md
     * "Window modes"): the window keeps the size of its mode.
     */
    @Override
    public void setRequestedOrientation(IBinder token, int requestedOrientation) {
        HostLog.record("client.setRequestedOrientation " + requestedOrientation);
        synchronized (ORIENTATIONS) {
            ORIENTATIONS.put(token, requestedOrientation);
        }
    }

    /**
     * Activity.getRequestedOrientation: what the activity asked for, else its
     * manifest's android:screenOrientation (ActivityInfo, as the original
     * PackageParser resolved it), as ActivityRecord answers.
     */
    @Override
    public int getRequestedOrientation(IBinder token) {
        synchronized (ORIENTATIONS) {
            Integer requested = ORIENTATIONS.get(token);
            if (requested != null) {
                return requested;
            }
        }
        android.app.Activity activity = token != null ? android.app.ActivityThread.currentActivityThread().getActivity(token) : null;
        HostPackageManager packages = HostActivityLauncher.packages();
        android.content.pm.ActivityInfo info = activity != null && packages != null
                ? packages.activityInfoQuietly(activity.getComponentName()) : null;
        return info != null ? info.screenOrientation : android.content.pm.ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED;
    }

    private static void report(String what, IBinder token) {
        if (HostActivityLauncher.interactive()) {
            HostTask.reported(what, token);
        } else {
            HostActivityLauncher.reported(what, token);
        }
    }

    // Product run only (HostTask); the fixture checks keep the AIDL defaults.
    @Override
    public boolean finishActivity(IBinder token, int code, Intent data, int finishTask) {
        if (!HostActivityLauncher.interactive()) {
            return false;
        }
        boolean all = finishTask == android.app.Activity.FINISH_TASK_WITH_ACTIVITY
                || finishTask == android.app.Activity.FINISH_TASK_WITH_ROOT_ACTIVITY && HostTask.taskFor(token, true) >= 0;
        return HostTask.finish(token, code, data) && (!all || HostTask.finishAll());
    }

    @Override
    public boolean finishActivityAffinity(IBinder token) {
        return HostActivityLauncher.interactive() && HostTask.finishAffinity(token);
    }

    @Override
    public void finishSubActivity(IBinder token, String resultWho, int requestCode) {
        if (HostActivityLauncher.interactive()) {
            HostTask.finishStarted(token, resultWho, requestCode);
        }
    }

    @Override
    public boolean navigateUpTo(IBinder token, Intent target, String resolvedType, int resultCode, Intent resultData) {
        return HostActivityLauncher.interactive() && HostTask.navigateUp(token, target, resultCode, resultData);
    }

    /** The app's window is minimised, and the task pauses and stops as on a device. */
    @Override
    public boolean moveActivityTaskToBack(IBinder token, boolean nonRoot) {
        HostLog.record("client.moveActivityTaskToBack");
        if (!HostActivityLauncher.interactive() || HostTask.taskFor(token, !nonRoot) < 0) {
            return false;
        }
        HostTask.moveToBack();
        return true;
    }

    @Override
    public boolean isTopOfTask(IBinder token) {
        return HostActivityLauncher.interactive() && HostTask.isTop(token);
    }

    /**
     * Back reached the activity itself: the back key, or an arrow in the app
     * that asks for the same (Activity.onBackPressed). As
     * ActivityClientController does, the activity is asked to finish. The first
     * activity stays, as on a phone, where Back only leaves the app: here the
     * window's close button does that.
     */
    @Override
    public void onBackPressed(IBinder token, android.app.IRequestFinishCallback callback) {
        if (!HostActivityLauncher.interactive()) {
            return;
        }
        boolean root = HostTask.taskFor(token, true) >= 0;
        HostLog.record("client.onBackPressed" + (root ? " root" : ""));
        if (!root) {
            try {
                callback.requestFinish();
            } catch (android.os.RemoteException e) {
                throw e.rethrowAsRuntimeException();
            }
        }
    }

    @Override
    public int getTaskForActivity(IBinder token, boolean onlyRoot) {
        return HostActivityLauncher.interactive() ? HostTask.taskFor(token, onlyRoot) : 0;
    }

    @Override
    public ComponentName getCallingActivity(IBinder token) {
        return HostActivityLauncher.interactive() ? HostTask.callingActivity(token) : null;
    }

    /** Who started the activity: another process's UID, when the engine says so. */
    @Override
    public int getLaunchedFromUid(IBinder token) {
        return HostActivityLauncher.interactive() ? HostTask.launchedFromUid(token) : android.os.Process.INVALID_UID;
    }

    @Override
    public String getLaunchedFromPackage(IBinder token) {
        return HostActivityLauncher.interactive() ? HostTask.launchedFromPackage(token) : null;
    }

    @Override
    public String getCallingPackage(IBinder token) {
        return HostActivityLauncher.interactive() ? HostTask.callingPackage(token) : null;
    }
}
