// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityManager;
import android.content.pm.ApplicationInfo;
import android.os.Debug;
import android.os.Process;

import java.io.BufferedReader;
import java.io.FileReader;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

/**
 * What ActivityManager tells an app about its own process and the memory of
 * the device. The app is in the foreground while its window is on the screen,
 * and what its services make it while that is minimised. Libraries look for their own process in the list to learn whether
 * they are in the main one, and use it without a null check.
 */
final class HostProcessInfo {
    /** ProcessList's lowest free memory for cached apps on a device with this much memory. */
    private static final long THRESHOLD = 216L * 1024 * 1024;

    private HostProcessInfo() {}

    static List<ActivityManager.RunningAppProcessInfo> processes() {
        List<ActivityManager.RunningAppProcessInfo> list = new ArrayList<>();
        ActivityManager.RunningAppProcessInfo own = new ActivityManager.RunningAppProcessInfo();
        fill(own);
        list.add(own);
        return list;
    }

    static void fill(ActivityManager.RunningAppProcessInfo out) {
        ApplicationInfo app = HostActivityLauncher.applicationInfo();
        out.pid = Process.myPid();
        out.uid = Process.myUid();
        if (app != null) {
            out.processName = app.processName != null ? app.processName : app.packageName;
            out.pkgList = new String[] {app.packageName};
        }
        int state = state();
        out.importance = ActivityManager.RunningAppProcessInfo.procStateToImportance(state);
        out.importanceReasonCode = ActivityManager.RunningAppProcessInfo.REASON_UNKNOWN;
        out.processState = state;
        out.isFocused = state == ActivityManager.PROCESS_STATE_TOP;
        out.flags = ActivityManager.RunningAppProcessInfo.FLAG_HAS_ACTIVITIES;
    }

    /** ActivityManager's PROCESS_STATE_ of the app: on the screen, or what keeps it when it is minimised or hidden. */
    static int state() {
        if (!HostTask.inBack()) {
            return ActivityManager.PROCESS_STATE_TOP;
        }
        int state = ActivityManager.PROCESS_STATE_LAST_ACTIVITY;
        for (ActivityManager.RunningServiceInfo service : HostServiceRecords.describe(Integer.MAX_VALUE)) {
            state = Math.min(state, service.foreground ? ActivityManager.PROCESS_STATE_FOREGROUND_SERVICE : ActivityManager.PROCESS_STATE_SERVICE);
        }
        return state;
    }

    /** The memory /proc/meminfo tells of. */
    static void memory(ActivityManager.MemoryInfo out) {
        try (BufferedReader reader = new BufferedReader(new FileReader("/proc/meminfo"))) {
            for (String line = reader.readLine(); line != null; line = reader.readLine()) {
                String[] parts = line.trim().split("\\s+");
                if (parts.length >= 2 && parts[0].equals("MemTotal:")) {
                    out.totalMem = Long.parseLong(parts[1]) * 1024;
                } else if (parts.length >= 2 && parts[0].equals("MemAvailable:")) {
                    out.availMem = Long.parseLong(parts[1]) * 1024;
                }
            }
        } catch (IOException | NumberFormatException e) {
            HostLog.record("activity.getMemoryInfo " + e);
        }
        out.advertisedMem = out.totalMem;
        out.threshold = THRESHOLD;
        out.hiddenAppThreshold = THRESHOLD;
        out.lowMemory = out.totalMem != 0 && out.availMem < THRESHOLD;
    }

    /** The app's own process in full; another's empty, as an app is told since Android 10. */
    static Debug.MemoryInfo[] memory(int[] pids) {
        Debug.MemoryInfo[] result = new Debug.MemoryInfo[pids.length];
        for (int i = 0; i < pids.length; i++) {
            result[i] = new Debug.MemoryInfo();
            if (pids[i] == Process.myPid()) {
                Runtime runtime = Runtime.getRuntime();
                Debug.MemoryInfo info = result[i];
                info.dalvikPss = (int) ((runtime.totalMemory() - runtime.freeMemory()) / 1024);
                info.dalvikPrivateDirty = info.dalvikPss;
                info.nativePss = (int) (Debug.getNativeHeapAllocatedSize() / 1024);
                info.nativePrivateDirty = info.nativePss;
                info.otherPss = (int) Math.max(0, Debug.getPss() - info.dalvikPss - info.nativePss);
                info.otherPrivateDirty = info.otherPss;
            }
        }
        return result;
    }
}
