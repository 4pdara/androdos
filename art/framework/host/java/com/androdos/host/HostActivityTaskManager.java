// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityManager;
import android.app.IActivityClientController;
import android.app.IApplicationThread;
import android.app.ProfilerInfo;
import android.content.IIntentSender;
import android.content.Intent;
import android.os.Bundle;
import android.app.IActivityTaskManager;
import android.os.Binder;
import android.os.IBinder;

/** Host side of {@code IActivityTaskManager} ({@code activity_task}). */
final class HostActivityTaskManager extends IActivityTaskManager.Default {
    static final String DESCRIPTOR = "android.app.IActivityTaskManager";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final HostActivityClientController client = new HostActivityClientController();

    HostActivityTaskManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    /** OpenGL ES 3.0: what the app GL layer gives apps (art/windows/NDK-HOST.md). */
    static final int GL_ES_VERSION = 0x00030000;

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public IActivityClientController getActivityClientController() {
        HostLog.record("activity_task.getActivityClientController");
        return client;
    }

    HostActivityClientController client() {
        return client;
    }

    /**
     * The app's tasks as IAppTask binders (ActivityManager.getAppTasks). The
     * host keeps no recents tasks with AppTask binders yet, so the list is
     * empty, never null (the default's null made NewPipe's first activity fail).
     */
    @Override
    public java.util.List<IBinder> getAppTasks(String callingPackage) {
        HostLog.record("activity_task.getAppTasks");
        return new java.util.ArrayList<>();
    }

    @Override
    public int startActivity(IApplicationThread caller, String callingPackage, String callingFeatureId,
            Intent intent, String resolvedType, IBinder resultTo, String resultWho, int requestCode, int flags,
            ProfilerInfo profilerInfo, Bundle options) {
        if (!HostActivityLauncher.interactive()) {
            HostLog.record("activity_task.startActivity " + intent);
            return ActivityManager.START_INTENT_NOT_RESOLVED;
        }
        return HostTask.startActivity(intent, resolvedType, resultTo, resultWho, requestCode);
    }

    /** Activity.startIntentSenderForResult: a PendingIntent for an activity, whose result goes to the caller. */
    @Override
    public int startActivityIntentSender(IApplicationThread caller, IIntentSender target, IBinder whitelistToken,
            Intent fillInIntent, String resolvedType, IBinder resultTo, String resultWho, int requestCode,
            int flagsMask, int flagsValues, Bundle options) {
        return HostActivityLauncher.interactive() && target != null
                ? HostTask.startSender(target, fillInIntent, resolvedType, resultTo, resultWho, requestCode)
                : ActivityManager.START_CANCELED;
    }

    /**
     * ActivityTaskManagerService.getDeviceConfigurationInfo (ActivityManager calls it here on Android 16) over the host's
     * configuration: touch screen, keyboard and navigation as the
     * Configuration gives them, and OpenGL ES 3.0, what the app GL layer gives
     * apps (an ES 2 request gets an ES 3 context; art/windows/NDK-HOST.md).
     * OsmAnd reads reqGlEsVersion while its application starts (null before,
     * matrix run 49393741511).
     */
    @Override
    public android.content.pm.ConfigurationInfo getDeviceConfigurationInfo() {
        android.content.res.Configuration config = HostActivityLauncher.currentConfiguration();
        android.content.pm.ConfigurationInfo info = new android.content.pm.ConfigurationInfo();
        info.reqTouchScreen = config.touchscreen;
        info.reqKeyboardType = config.keyboard;
        info.reqNavigation = config.navigation;
        if (config.navigation == android.content.res.Configuration.NAVIGATION_DPAD
                || config.navigation == android.content.res.Configuration.NAVIGATION_TRACKBALL) {
            info.reqInputFeatures |= android.content.pm.ConfigurationInfo.INPUT_FEATURE_FIVE_WAY_NAV;
        }
        if (config.keyboard != android.content.res.Configuration.KEYBOARD_UNDEFINED
                && config.keyboard != android.content.res.Configuration.KEYBOARD_NOKEYS) {
            info.reqInputFeatures |= android.content.pm.ConfigurationInfo.INPUT_FEATURE_HARD_KEYBOARD;
        }
        info.reqGlEsVersion = GL_ES_VERSION;
        HostLog.record("activity.getDeviceConfigurationInfo");
        return info;
    }
}
