// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.app.ActivityThread;
import android.app.ContentProviderHolder;
import android.content.ContentProvider;
import android.content.pm.ApplicationInfo;
import android.content.pm.ProviderInfo;
import android.os.Process;
import android.provider.CalendarContract;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * The calendar store of the app ({@code com.android.calendar} authority):
 * Android's own CalendarProvider (art/framework/CALENDAR-HOST.md), built by
 * scripts/calendar-provider-build.py into a jar of its own, so that its classes
 * and those an app brings under the same names (com.android.calendarcommon2)
 * do not meet. Its database is in {@code .androdos/calendar} of the app's data.
 *
 * <p>The two calendar permissions are the app's from its first request on, with
 * no question: behind them is only what this app wrote itself. Until it asks it
 * does not hold them, as on Android, so that it takes its usual way.
 */
final class HostCalendar {
    static final String AUTHORITY = CalendarContract.AUTHORITY;
    private static final File JAR = new File("/system/framework/CalendarProvider.jar");
    private static final String CLASS = "com.android.providers.calendar.HostedCalendarProvider";
    private static final String PACKAGE = "com.android.providers.calendar";
    private static final List<String> PERMISSIONS = Arrays.asList(Manifest.permission.READ_CALENDAR, Manifest.permission.WRITE_CALENDAR);
    private static final Object LOCK = new Object();
    private static Set<String> granted;
    private static final Object PROVIDER = new Object();
    private static ContentProvider provider;

    private HostCalendar() {}

    /** Whether this engine has the provider and the permission is one of its two. */
    static boolean guards(String permission) {
        return PERMISSIONS.contains(permission) && JAR.isFile();
    }

    private static File folder() {
        return new File(HostActivityLauncher.applicationInfo().dataDir, ".androdos");
    }

    private static File directory() {
        return new File(folder(), "calendar");
    }

    /** One permission a line. */
    private static File decisions() {
        return new File(folder(), "calendar-permissions.txt");
    }

    /** Whether the app asked for a permission of its manifest before, in this run or an earlier one. */
    static boolean granted(String permission) {
        synchronized (LOCK) {
            if (granted == null) {
                granted = new HashSet<>();
                try {
                    if (decisions().isFile()) {
                        granted.addAll(Files.readAllLines(decisions().toPath(), StandardCharsets.UTF_8));
                        granted.retainAll(PERMISSIONS);
                    }
                } catch (IOException e) {
                    HostLog.record("calendar.permissions not read: " + e.getClass().getName());
                }
            }
            return granted.contains(permission);
        }
    }

    /** The app's request ({@link HostPermissionRequest}) for one its manifest names. */
    static void grant(String permission) {
        synchronized (LOCK) {
            if (granted(permission)) {
                return;
            }
            granted.add(permission);
            StringBuilder lines = new StringBuilder();
            for (String held : PERMISSIONS) {
                if (granted.contains(held)) {
                    lines.append(held).append('\n');
                }
            }
            folder().mkdirs();
            try (FileOutputStream out = new FileOutputStream(decisions())) {
                out.write(lines.toString().getBytes(StandardCharsets.UTF_8));
            } catch (IOException e) {
                HostLog.record("calendar.permissions not kept: " + e.getClass().getName());  // the app asks again in its next run
            }
        }
    }

    private static boolean mayOpen() {
        int uid = Process.myUid();
        return HostPermissions.holds(Manifest.permission.READ_CALENDAR, uid) || HostPermissions.holds(Manifest.permission.WRITE_CALENDAR, uid);
    }

    /** The provider, made when it is first asked for; null in an engine without it. Without a permission the activity manager refuses, with this text. */
    static ContentProviderHolder holder() {
        if (!JAR.isFile()) {
            return null;
        }
        if (!mayOpen()) {
            throw new SecurityException("Permission Denial: opening provider " + PACKAGE + ".CalendarProvider2 from ProcessRecord (pid="
                    + Process.myPid() + ", uid=" + Process.myUid() + ") requires " + Manifest.permission.READ_CALENDAR
                    + " or " + Manifest.permission.WRITE_CALENDAR);
        }
        synchronized (PROVIDER) {
            if (provider == null) {
                provider = create();
            }
            ContentProviderHolder holder = new ContentProviderHolder(info());
            holder.provider = provider.getIContentProvider();
            holder.noReleaseNeeded = true;
            return holder;
        }
    }

    private static ProviderInfo info() {
        ProviderInfo info = new ProviderInfo();
        info.authority = AUTHORITY;
        info.name = PACKAGE + ".CalendarProvider2";
        info.packageName = PACKAGE;
        info.exported = true;
        info.readPermission = Manifest.permission.READ_CALENDAR;
        info.writePermission = Manifest.permission.WRITE_CALENDAR;
        info.applicationInfo = new ApplicationInfo();
        info.applicationInfo.packageName = PACKAGE;
        info.applicationInfo.uid = Process.SYSTEM_UID;
        return info;
    }

    private static ContentProvider create() {
        File directory = directory();
        directory.mkdirs();
        ContentProvider made;
        try {
            ClassLoader loader = new dalvik.system.PathClassLoader(JAR.getPath(), HostCalendar.class.getClassLoader());
            made = (ContentProvider) Class.forName(CLASS, true, loader).getConstructor(File.class, String.class)
                    .newInstance(directory, HostActivityLauncher.packageName());
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException("The calendar provider cannot be made", e);
        }
        made.attachInfo(ActivityThread.currentActivityThread().getSystemContext(), info());
        return made;
    }

    /** At the app's start, as after a boot: the reminders it set in an earlier run wait again, also when it does not look at them. */
    static void started() {
        if (!JAR.isFile() || !new File(directory(), "calendar.db").isFile() || !mayOpen()) {
            return;
        }
        Thread thread = new Thread("CalendarStart") {
            @Override public void run() {
                try {
                    holder();
                } catch (RuntimeException e) {
                    HostLog.record("calendar.start " + e.getClass().getName());
                }
            }
        };
        thread.setDaemon(true);
        thread.start();
    }
}
