// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.Activity;
import android.app.role.RoleManager;
import android.bluetooth.BluetoothAdapter;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.os.Process;
import android.provider.Settings;

import java.util.ArrayList;
import java.util.List;

/**
 * The permission and role requests an app starts (PermissionController's
 * GrantPermissionsActivity and RequestRoleActivity on a device):
 * {@code PackageManager.ACTION_REQUEST_PERMISSIONS} (Activity.requestPermissions)
 * and {@code RoleManager.ACTION_REQUEST_ROLE}, and its default apps screen
 * ({@code Settings.ACTION_MANAGE_DEFAULT_APPS_SETTINGS}, ManageDefaultAppsActivity:
 * Olauncher opens it from onStart, matrix run 49607919329). Without them the app's
 * startActivity failed with ActivityNotFoundException (matrix run
 * 49181225572: Fossify Gallery, Etar, Fossify Launcher).
 *
 * <p>For the microphone, location, camera and Bluetooth the Windows user is asked, once
 * per app and device, in the engine's own dialog ({@link HostDeviceAccess}),
 * and in the same way for notifications ({@link HostNotifications});
 * the answer reaches the app when the user gave it. The calendar permissions of
 * its manifest are given by the request itself ({@link HostCalendar}). Every other request is
 * answered at once with the host's own policy ({@link HostPermissions}), as
 * the controller answers for a
 * permission whose state is already decided. Each requested permission gets
 * the result {@link HostPermissions#check} gives the app (granted for the
 * policy's permissions it requested, denied for every other); a role request
 * and the default apps screen are cancelled (the host offers no role,
 * {@link HostRoleManager}). On a device
 * the controller runs in its own process, so no activity of it ever runs in
 * the app's process (an app may require every activity of its process to be
 * its own: Material Files, run 49236705704); the host answers the same way,
 * without an activity: {@link HostTask} resolves the request to this
 * component, never launches it, and delivers {@link #answer} to the caller
 * (onRequestPermissionsResult / onActivityResult) as the result of the
 * request.
 *
 * <p>{@code BluetoothAdapter.ACTION_REQUEST_ENABLE} (Settings' RequestPermissionActivity)
 * is answered here too: the engine asks the user and turns Windows' Bluetooth on
 * ({@link HostBluetooth#turnOn}). Being discoverable is not offered.
 *
 * <p>So are the pages of Settings that say yes or no for one app
 * ({@link #granted}, SOUNDS-HOST.md "Settings pages"): what the app may do
 * anyway is said to its user and answered with yes, so that it does not ask
 * again; for its notifications the user is asked while nothing is decided, and
 * after that told where to change it.
 */
final class HostPermissionRequest {
    /** Turning Bluetooth on, among what {@link #toAsk} names. */
    private static final String BLUETOOTH_ON = "bluetooth on";

    private HostPermissionRequest() {}

    /** Whether the host answers this intent (only when the app has no activity for it). */
    static boolean handles(Intent intent) {
        String action = intent == null ? null : intent.getAction();
        return PackageManager.ACTION_REQUEST_PERMISSIONS.equals(action) || RoleManager.ACTION_REQUEST_ROLE.equals(action)
                || android.provider.Settings.ACTION_MANAGE_DEFAULT_APPS_SETTINGS.equals(action) || vpn(intent)
                || BluetoothAdapter.ACTION_REQUEST_ENABLE.equals(action) || BluetoothAdapter.ACTION_REQUEST_DISCOVERABLE.equals(action)
                || HostDesktop.available() && (granted(action) != null || notifications(action));
    }

    /** What an app is told of a right it has here without asking: HostDesktop's text; null for any other page. */
    private static String granted(String action) {
        if (Settings.ACTION_REQUEST_SCHEDULE_EXACT_ALARM.equals(action)) {  // HostAlarmManager.canScheduleExactAlarms
            return "exact-alarms";
        }
        if (Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS.equals(action)
                || Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS.equals(action)) {  // HostDeviceIdle
            return "battery";
        }
        // A normal permission (HostNotificationManager.canUseFullScreenIntent); without it the page is not for this app.
        return Settings.ACTION_MANAGE_APP_USE_FULL_SCREEN_INTENT.equals(action)
                && HostPermissions.holds("android.permission.USE_FULL_SCREEN_INTENT", Process.myUid()) ? "full-screen" : null;
    }

    /** The pages of an app's notifications (that of one channel is HostSoundPicker's once they are allowed). */
    private static boolean notifications(String action) {
        return Settings.ACTION_APP_NOTIFICATION_SETTINGS.equals(action) || Settings.ACTION_CHANNEL_NOTIFICATION_SETTINGS.equals(action)
                || Settings.ACTION_ALL_APPS_NOTIFICATION_SETTINGS.equals(action);
    }

    /** VpnService.prepare's question (it names the system's dialog, not an action). */
    static boolean vpn(Intent intent) {
        return intent != null && intent.getComponent() != null && "com.android.vpndialogs".equals(intent.getComponent().getPackageName());
    }

    /** Whether an activity this component resolves to is the host's answer. */
    static boolean is(ActivityInfo info) {
        return info != null && HostPermissionRequest.class.getName().equals(info.name);
    }

    /** The request as a component of the app (resolved, never launched). */
    static ResolveInfo resolveInfo(ApplicationInfo app) {
        ActivityInfo info = new ActivityInfo();
        info.name = HostPermissionRequest.class.getName();
        info.packageName = app.packageName;
        info.applicationInfo = app;
        info.processName = app.processName;
        info.exported = false;
        info.enabled = true;
        info.theme = android.R.style.Theme_NoDisplay;
        info.launchMode = ActivityInfo.LAUNCH_MULTIPLE;
        info.screenOrientation = ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED;
        ResolveInfo resolved = new ResolveInfo();
        resolved.activityInfo = info;
        resolved.match = 0x00108000;
        return resolved;
    }

    /**
     * The devices the request is about that the user has not decided on yet,
     * and the notifications; empty when {@link #answer} needs no question.
     */
    static List<String> toAsk(Intent intent) {
        List<String> devices = new ArrayList<>();
        if (BluetoothAdapter.ACTION_REQUEST_ENABLE.equals(intent.getAction()) && HostBluetooth.mayConnect() && !HostBluetooth.enabled()) {
            devices.add(BLUETOOTH_ON);
        }
        if (notifications(intent.getAction()) && HostNotifications.unasked()) {
            devices.add(HostNotifications.NAME);
        }
        String[] names = PackageManager.ACTION_REQUEST_PERMISSIONS.equals(intent.getAction())
                ? intent.getStringArrayExtra(PackageManager.EXTRA_REQUEST_PERMISSIONS_NAMES) : null;
        for (String name : names == null ? new String[0] : names) {
            String device = HostPermissions.device(name, Process.myUid());
            if (device != null && !devices.contains(device) && HostDeviceAccess.UNASKED.equals(HostDeviceAccess.check(device))) {
                devices.add(device);
            }
            if (HostPermissions.notifications(name, Process.myUid()) && HostNotifications.unasked()) {
                devices.add(HostNotifications.NAME);
            }
        }
        return devices;
    }

    /** Asks the user about one of them, and waits. */
    static void ask(String device) {
        if (HostNotifications.NAME.equals(device)) {
            HostNotifications.ask();
        } else if (BLUETOOTH_ON.equals(device)) {
            HostBluetooth.turnOn();
        } else {
            HostDeviceAccess.ask(device);
        }
    }

    /** The result code and data of the request; {@code asked}: the user has just answered it. */
    static Object[] answer(Intent intent, boolean asked) {
        String right = granted(intent.getAction());
        if (right != null) {
            HostLog.record("settings.request " + right + " -> has it");
            HostToast.show(null, HostDesktop.text(right), 3500, null, null);
            return new Object[] {Activity.RESULT_OK, null};
        }
        if (notifications(intent.getAction())) {
            boolean enabled = HostNotifications.enabled();
            HostLog.record("settings.request notifications -> " + enabled);
            if (!asked) {
                HostToast.show(null, HostDesktop.text("notification-settings"), 3500, null, null);
            }
            return new Object[] {enabled ? Activity.RESULT_OK : Activity.RESULT_CANCELED, null};
        }
        if (PackageManager.ACTION_REQUEST_PERMISSIONS.equals(intent.getAction())) {
            String[] names = intent.getStringArrayExtra(PackageManager.EXTRA_REQUEST_PERMISSIONS_NAMES);
            if (names == null) {
                names = new String[0];
            }
            int[] results = new int[names.length];
            StringBuilder answered = new StringBuilder();
            for (int i = 0; i < names.length; i++) {
                if (HostPermissions.calendar(names[i], Process.myUid())) {
                    HostCalendar.grant(names[i]);
                }
                results[i] = HostPermissions.check(names[i], Process.myUid());
                answered.append(' ').append(names[i]).append('=').append(results[i] == PackageManager.PERMISSION_GRANTED ? "granted" : "denied");
            }
            HostLog.record("permission.request" + answered);
            Intent result = new Intent(PackageManager.ACTION_REQUEST_PERMISSIONS);
            result.putExtra(PackageManager.EXTRA_REQUEST_PERMISSIONS_NAMES, names);
            result.putExtra(PackageManager.EXTRA_REQUEST_PERMISSIONS_RESULTS, results);
            return new Object[] {Activity.RESULT_OK, result};
        }
        if (android.provider.Settings.ACTION_MANAGE_DEFAULT_APPS_SETTINGS.equals(intent.getAction())) {
            // The default apps screen: the user leaves it without choosing (no role is offered).
            HostLog.record("role.manageDefaultApps -> unchanged");
            return new Object[] {Activity.RESULT_CANCELED, null};
        }
        if (vpn(intent)) {
            // An app cannot route the PC's traffic (HostVpnManager): as if the user refused.
            HostLog.record("vpn.request -> not granted");
            return new Object[] {Activity.RESULT_CANCELED, null};
        }
        if (BluetoothAdapter.ACTION_REQUEST_ENABLE.equals(intent.getAction())) {
            boolean on = HostBluetooth.mayConnect() && HostBluetooth.enabled();
            HostLog.record("bluetooth.request enable -> " + on);
            return new Object[] {on ? Activity.RESULT_OK : Activity.RESULT_CANCELED, null};
        }
        if (BluetoothAdapter.ACTION_REQUEST_DISCOVERABLE.equals(intent.getAction())) {
            HostLog.record("bluetooth.request discoverable -> no");
            return new Object[] {Activity.RESULT_CANCELED, null};
        }
        HostLog.record("role.request " + intent.getStringExtra(Intent.EXTRA_ROLE_NAME) + " -> not granted");
        return new Object[] {Activity.RESULT_CANCELED, null};
    }
}
