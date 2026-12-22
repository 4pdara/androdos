// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.Manifest;
import android.app.Activity;
import android.app.AppOpsManager;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.widget.TextView;

import java.util.Arrays;

/**
 * What an app sees of the Windows user's decisions about the microphone,
 * location and camera (art/framework/DEVICE-ACCESS.md): nothing before the
 * question, the answer after it, and a decision taken back while it runs.
 * scripts/apps-windows-tests.py answers the questions; each step writes
 * "name=ok" (or what went wrong) to files/apps.txt.
 */
final class Devices {
    private static final String MICROPHONE = Manifest.permission.RECORD_AUDIO;
    private static final String CAMERA = Manifest.permission.CAMERA;
    private static final String FINE = Manifest.permission.ACCESS_FINE_LOCATION;
    private static final String COARSE = Manifest.permission.ACCESS_COARSE_LOCATION;
    private static final int DISMISSED = 21;
    private static final int DENIED = 22;
    private static final int KEPT = 23;
    private static final int ALLOWED = 24;
    private static final int TAKEN_BACK = 25;
    private static final Handler main = new Handler(Looper.getMainLooper());

    private Devices() {}

    static void start(final Activity activity) {
        TextView view = new TextView(activity);
        view.setText("Devices");
        activity.setContentView(view);
        main.postDelayed(new Runnable() {
            @Override public void run() {
                record(activity, "unasked", state(activity, false, false, false, null) + (activity.shouldShowRequestPermissionRationale(MICROPHONE) ? "rationale" : ""));
                activity.requestPermissions(new String[] {MICROPHONE}, DISMISSED);
            }
        }, 1500);
    }

    private static void record(Activity activity, String key, String problem) {
        AppsActivity.record(activity, key, problem.isEmpty() ? "ok" : problem);
    }

    /** Empty when the permissions, the app ops and the package's flags are as said. */
    private static String state(Activity activity, boolean microphone, boolean location, boolean camera, String result) {
        String[] names = {MICROPHONE, FINE, COARSE, CAMERA};
        String[] ops = {AppOpsManager.OPSTR_RECORD_AUDIO, AppOpsManager.OPSTR_FINE_LOCATION, AppOpsManager.OPSTR_COARSE_LOCATION, AppOpsManager.OPSTR_CAMERA};
        boolean[] want = {microphone, location, location, camera};
        StringBuilder wrong = new StringBuilder(result == null ? "" : result);
        try {
            PackageInfo info = activity.getPackageManager().getPackageInfo(activity.getPackageName(), PackageManager.GET_PERMISSIONS);
            for (int i = 0; i < names.length; i++) {
                boolean held = activity.checkSelfPermission(names[i]) == PackageManager.PERMISSION_GRANTED;
                int mode = activity.getSystemService(AppOpsManager.class).unsafeCheckOpNoThrow(ops[i], Process.myUid(), activity.getPackageName());
                int at = Arrays.asList(info.requestedPermissions).indexOf(names[i]);
                boolean listed = at >= 0 && (info.requestedPermissionsFlags[at] & PackageInfo.REQUESTED_PERMISSION_GRANTED) != 0;
                if (held != want[i] || listed != want[i] || (mode == AppOpsManager.MODE_ALLOWED) != want[i]) {
                    wrong.append(names[i]).append(" held=").append(held).append(" listed=").append(listed).append(" op=").append(mode).append("; ");
                }
            }
        } catch (PackageManager.NameNotFoundException e) {
            wrong.append(e);
        }
        return wrong.toString();
    }

    private static String all(int[] results, int count, int want) {
        for (int result : results) {
            count -= result == want ? 1 : 1000;
        }
        return count == 0 ? "" : Arrays.toString(results) + "; ";
    }

    static void result(final Activity activity, int request, int[] results) {
        int denied = PackageManager.PERMISSION_DENIED;
        switch (request) {
            case DISMISSED:  // closed without an answer: may ask again
                record(activity, "dismissed", state(activity, false, false, false, all(results, 1, denied))
                        + (activity.shouldShowRequestPermissionRationale(MICROPHONE) ? "" : "no rationale"));
                activity.requestPermissions(new String[] {MICROPHONE}, DENIED);
                break;
            case DENIED:
                record(activity, "denied", state(activity, false, false, false, all(results, 1, denied))
                        + (activity.shouldShowRequestPermissionRationale(MICROPHONE) ? "rationale" : ""));
                activity.requestPermissions(new String[] {MICROPHONE}, KEPT);  // answered without a question
                break;
            case KEPT:
                record(activity, "denied_kept", state(activity, false, false, false, all(results, 1, denied)));
                activity.requestPermissions(new String[] {CAMERA, FINE, COARSE}, ALLOWED);  // two questions
                break;
            case ALLOWED:
                record(activity, "allowed", state(activity, false, true, true, all(results, 3, PackageManager.PERMISSION_GRANTED)));
                waitForChange(activity, 240);
                break;
            case TAKEN_BACK:
                record(activity, "taken_back", state(activity, false, true, false, all(results, 1, denied)));
                record(activity, "devices_end", "");
                break;
            default:
                break;
        }
    }

    /** The user blocks the camera in the manager while the app runs. */
    private static void waitForChange(final Activity activity, final int tries) {
        main.postDelayed(new Runnable() {
            @Override public void run() {
                if (tries > 0 && activity.checkSelfPermission(CAMERA) == PackageManager.PERMISSION_GRANTED) {
                    waitForChange(activity, tries - 1);
                } else {
                    activity.requestPermissions(new String[] {CAMERA}, TAKEN_BACK);
                }
            }
        }, 500);
    }
}
