// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.Activity;
import android.app.role.RoleManager;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.os.Bundle;
import android.os.Process;

/**
 * The permission and role requests an app starts (PermissionController's
 * GrantPermissionsActivity and RequestRoleActivity on a device):
 * {@code PackageManager.ACTION_REQUEST_PERMISSIONS} (Activity.requestPermissions)
 * and {@code RoleManager.ACTION_REQUEST_ROLE}. Without them the app's
 * startActivity failed with ActivityNotFoundException (matrix run
 * 49181225572: Fossify Gallery, Etar, Fossify Launcher).
 *
 * <p>There is no prompt yet: the request is answered with the host's own
 * policy ({@link HostPermissions}), as the controller answers for a
 * permission whose state is already decided. Each requested permission gets
 * the result {@link HostPermissions#check} gives the app (granted for the
 * policy's permissions it requested, denied for every other); a role request
 * is cancelled (the host offers no role, {@link HostRoleManager}). It runs in
 * the app's process as one of its activities with a theme that draws nothing,
 * finishing in onCreate, so the app's own activity gets
 * onRequestPermissionsResult / onActivityResult as on a device.
 */
public final class HostPermissionRequest extends Activity {
    /** Whether the host answers this intent (only when the app has no activity for it). */
    static boolean handles(Intent intent) {
        String action = intent == null ? null : intent.getAction();
        return PackageManager.ACTION_REQUEST_PERMISSIONS.equals(action) || RoleManager.ACTION_REQUEST_ROLE.equals(action);
    }

    /** The request as one of the app's activities (same package and process), drawing nothing. */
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

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        Intent intent = getIntent();
        if (PackageManager.ACTION_REQUEST_PERMISSIONS.equals(intent.getAction())) {
            String[] names = intent.getStringArrayExtra(PackageManager.EXTRA_REQUEST_PERMISSIONS_NAMES);
            if (names == null) {
                names = new String[0];
            }
            int[] results = new int[names.length];
            StringBuilder answered = new StringBuilder();
            for (int i = 0; i < names.length; i++) {
                results[i] = HostPermissions.check(names[i], Process.myUid());
                answered.append(' ').append(names[i]).append('=').append(results[i] == PackageManager.PERMISSION_GRANTED ? "granted" : "denied");
            }
            HostLog.record("permission.request" + answered);
            Intent result = new Intent(PackageManager.ACTION_REQUEST_PERMISSIONS);
            result.putExtra(PackageManager.EXTRA_REQUEST_PERMISSIONS_NAMES, names);
            result.putExtra(PackageManager.EXTRA_REQUEST_PERMISSIONS_RESULTS, results);
            setResult(RESULT_OK, result);
        } else {
            HostLog.record("role.request " + intent.getStringExtra(Intent.EXTRA_ROLE_NAME) + " -> not granted");
            setResult(RESULT_CANCELED);
        }
        finish();
    }
}
