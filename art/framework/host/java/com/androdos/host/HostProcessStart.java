// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
package com.androdos.host;

import android.app.ActivityThread;
import android.os.Build;
import android.os.Process;
import android.os.SystemProperties;
import com.android.internal.os.RuntimeInit;
import dalvik.system.RuntimeHooks;
import java.util.TimeZone;
import java.util.function.Supplier;
import java.util.logging.LogManager;
import libcore.content.type.MimeMap;

/**
 * What every app process has before any code of the app runs: the parts of the original
 * {@code RuntimeInit.preForkInit} and {@code commonInit} (the zygote's work; here the engine
 * starts the process and drives ActivityThread itself).
 */
final class HostProcessStart {
    private HostProcessStart() {}

    static void apply() {
        // The full table of file types (URLConnection, MimeTypeMap); libcore alone knows a few.
        MimeMap.setDefaultSupplier(new Supplier<MimeMap>() {
            @Override public MimeMap get() { return android.content.type.DefaultMimeMapFactory.create(); }
        });

        // The device's time zone. A default taken before this point was GMT.
        RuntimeHooks.setTimeZoneIdSupplier(new Supplier<String>() {
            @Override public String get() { return SystemProperties.get("persist.sys.timezone"); }
        });
        TimeZone.setDefault(null);

        // The user agent of HttpURLConnection, which apps read too.
        System.setProperty("http.agent", userAgent());

        // java.util.logging goes to the log.
        LogManager.getLogManager().reset();
        new com.android.internal.logging.AndroidConfig();

        // An exception no code of the app catches is always in the log ("FATAL EXCEPTION"), also when
        // the app has its own handler: crash reporters replace the default one and end the process.
        RuntimeHooks.setUncaughtExceptionPreHandler(new Thread.UncaughtExceptionHandler() {
            @Override public void uncaughtException(Thread thread, Throwable error) {
                RuntimeInit.logUncaught(thread.getName(), ActivityThread.currentProcessName(), Process.myPid(), error);
            }
        });
        // The original default handler then ends the process. Here the thread ends and the app stays:
        // what a thread of a library lacks on this host need not take the app's window with it. The
        // main thread's exceptions come to the activity host, which ends the run.
        Thread.setDefaultUncaughtExceptionHandler(new Thread.UncaughtExceptionHandler() {
            @Override public void uncaughtException(Thread thread, Throwable error) {
                HostLog.record("thread.uncaught " + thread.getName() + " " + error.getClass().getName());
            }
        });
    }

    /** As {@code RuntimeInit.getDefaultUserAgent}. */
    private static String userAgent() {
        StringBuilder text = new StringBuilder("Dalvik/").append(System.getProperty("java.vm.version")).append(" (Linux; U; Android ");
        String version = Build.VERSION.RELEASE_OR_CODENAME;
        text.append(version.isEmpty() ? "1.0" : version);
        if ("REL".equals(Build.VERSION.CODENAME) && !Build.MODEL.isEmpty()) {
            text.append("; ").append(Build.MODEL);
        }
        if (!Build.ID.isEmpty()) {
            text.append(" Build/").append(Build.ID);
        }
        return text.append(')').toString();
    }
}
