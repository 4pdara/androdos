// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.webkit.MimeTypeMap;

import java.io.BufferedReader;
import java.io.FileReader;
import java.io.IOException;
import java.net.URLConnection;
import java.time.Instant;
import java.time.ZoneId;
import java.util.Arrays;
import java.util.Calendar;
import java.util.Date;
import java.util.TimeZone;

/** What every process has on a device before the app's first line runs (scripts/apps-windows-tests.py). */
final class AsAndroid {
    static final String[] CHECKS = {"time_zone", "time_zones", "file_types", "http_agent", "class_loaders", "uncaught",
        "maps", "abi", "provider_order", "library_of_library"};
    /** 1 July 2026, 12:00 UTC: Israel's summer time. */
    private static final long SUMMER = 1782907200000L;

    private AsAndroid() {
    }

    // In libinner.so. The app loads only libouter.so, which needs it: dlsym finds what the
    // libraries of a library export, and so does the runtime when it looks for a method.
    private static native int inner(int value);
    /** localtime_r's distance from UTC in seconds. */
    private static native int offset(long seconds);

    /** null when right, else what was wrong. */
    static String run(String name, final Context context) throws Exception {
        switch (name) {
            case "time_zone": {  // the Windows host's, "Israel Standard Time" in this test
                System.loadLibrary("outer");
                TimeZone zone = TimeZone.getDefault();
                Calendar calendar = Calendar.getInstance();
                calendar.setTimeInMillis(SUMMER);
                String got = zone.getID() + " " + ZoneId.systemDefault() + " " + zone.getOffset(SUMMER) / 3600000
                        + " " + calendar.get(Calendar.HOUR_OF_DAY) + " " + offset(SUMMER / 1000) / 3600
                        + " " + android.icu.util.TimeZone.getDefault().getID()
                        + " " + new java.text.SimpleDateFormat("HH:mm", java.util.Locale.US).format(new Date(SUMMER))
                        + " " + android.text.format.DateFormat.format("kk:mm", SUMMER);
                return "Asia/Jerusalem Asia/Jerusalem 3 15 3 Asia/Jerusalem 15:00 15:00".equals(got) ? null : got;
            }
            case "time_zones": {
                int hours = ZoneId.of("America/New_York").getRules().getOffset(Instant.ofEpochMilli(SUMMER)).getTotalSeconds() / 3600;
                int count = TimeZone.getAvailableIDs().length;
                String utc = TimeZone.getTimeZone("UTC").getID() + " " + ZoneId.of("UTC");
                return hours == -4 && count > 400 && "UTC UTC".equals(utc)
                        && Arrays.asList(TimeZone.getAvailableIDs()).contains("Asia/Jerusalem") ? null : hours + " " + count + " " + utc;
            }
            case "file_types": {
                String got = URLConnection.guessContentTypeFromName("a.webp") + " " + MimeTypeMap.getSingleton().getMimeTypeFromExtension("apk")
                        + " " + MimeTypeMap.getSingleton().getExtensionFromMimeType("application/pdf");
                return "image/webp application/vnd.android.package-archive pdf".equals(got) ? null : got;
            }
            case "http_agent": {
                String agent = System.getProperty("http.agent");
                return agent != null && agent.startsWith("Dalvik/") && agent.contains("Android") ? null : agent;
            }
            case "class_loaders": {  // microG gives a map its own classes by asking the runtime's loader, which knows none of an app's
                ClassLoader runtime = ClassLoader.getSystemClassLoader();
                try {
                    return "the runtime's loader has the app's class of " + runtime.loadClass(AsAndroid.class.getName()).getClassLoader();
                } catch (ClassNotFoundException e) {
                    // as on a phone
                }
                return runtime.loadClass("android.app.Activity") != Activity.class ? "Activity of another loader"
                        : Thread.currentThread().getContextClassLoader() != context.getClassLoader() ? "the thread's loader is " + Thread.currentThread().getContextClassLoader()
                        : ".".equals(System.getProperty("java.class.path")) ? null : "java.class.path is " + System.getProperty("java.class.path");
            }
            case "uncaught": {  // crash reporters keep the handler before theirs, and end the process when there is none
                Thread.UncaughtExceptionHandler before = Thread.getDefaultUncaughtExceptionHandler();
                if (before == null) {
                    return "no default handler";
                }
                final String[] seen = new String[1];
                Thread thread = new Thread("fails") {
                    @Override public void run() {
                        throw new IllegalStateException("thrown to be in the log");
                    }
                };
                Thread.setDefaultUncaughtExceptionHandler(new Thread.UncaughtExceptionHandler() {
                    @Override public void uncaughtException(Thread failed, Throwable error) {
                        seen[0] = failed.getName();
                    }
                });
                thread.start();
                thread.join();
                Thread.setDefaultUncaughtExceptionHandler(before);
                return "fails".equals(seen[0]) ? null : "the app's handler saw " + seen[0];
            }
            case "maps": {  // where an app looks for the runtime and the linker
                boolean art = false, linker = false;
                try (BufferedReader in = new BufferedReader(new FileReader("/proc/self/maps"))) {
                    for (String line; (line = in.readLine()) != null; ) {
                        art |= line.endsWith("/lib64/libart.so");
                        linker |= line.endsWith("/bin/linker64");
                    }
                }
                return art && linker ? null : "libart " + art + " linker " + linker;
            }
            case "abi": {
                Object abi = ApplicationInfo.class.getField("primaryCpuAbi").get(context.getApplicationInfo());
                return "x86_64".equals(abi) ? null : String.valueOf(abi);
            }
            case "provider_order":
                return "First Later AlsoLater ".equals(Providers.order) ? null : Providers.order;
            case "library_of_library":
                System.loadLibrary("outer");
                return inner(41) == 42 ? null : "another answer";
            default:
                throw new IOException(name);
        }
    }
}
