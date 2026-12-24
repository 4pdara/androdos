// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlarmManager;
import android.app.Application;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.ComponentCallbacks2;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.res.Configuration;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.widget.EditText;

import java.io.File;

/**
 * An app whose window the user closed while it goes on
 * (art/framework/BACKGROUND-HOST.md). scripts/apps-windows-tests.py closes,
 * opens and ends it. In files/apps.txt: how often its activity stopped,
 * resumed and was destroyed ("bg_stops" ...), the text the user would have
 * typed, as it is at each resume ("bg_kept"), and what came while it was
 * hidden: an exact alarm, a broadcast's alarm (which shows a notification and
 * tries to open a screen) and the memory calls. With "hang" in files/background
 * its main thread stops answering two seconds after it was hidden; with
 * "quiet" it sets no alarms, and with "browser" it signs in instead ({@link SignIn}).
 */
final class Background {
    private static final String ALARM = "com.androdos.appsfixture.BACKGROUND_ALARM";
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static final int[] counts = new int[6];
    private static boolean resumed;
    private static String trims = "";

    private Background() {}

    private static void count(Context context, int which, String key) {
        AppsActivity.record(context, key, String.valueOf(++counts[which]));
    }

    static void start(final Activity activity) {
        final long how = new File(activity.getFilesDir(), "background").length();
        final boolean hangs = how == "hang".length();
        final boolean signs = how == "browser".length();
        final boolean quiet = how == "quiet".length() || signs;
        final EditText text = new EditText(activity);
        text.setText("typed " + SystemClock.elapsedRealtimeNanos());
        activity.setContentView(text);
        activity.getSystemService(NotificationManager.class).createNotificationChannel(
                new NotificationChannel("background", "Background", NotificationManager.IMPORTANCE_HIGH));
        AppsActivity.record(activity, "bg_typed", text.getText().toString());
        if (signs) {
            SignIn.start(activity);
        }
        count(activity, 0, "bg_created");
        activity.getApplication().registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
            @Override public void onActivityCreated(Activity other, Bundle state) {
                count(other, 0, "bg_created");
            }

            @Override public void onActivityStarted(Activity other) {}

            @Override public void onActivityResumed(Activity other) {
                resumed = true;
                AppsActivity.record(other, "bg_kept", other == activity ? text.getText().toString() : "another activity");
                count(other, 1, "bg_resumes");
            }

            @Override public void onActivityPaused(Activity other) {
                resumed = false;
            }

            @Override public void onActivityStopped(Activity other) {
                count(other, 2, "bg_stops");
                if (activity.isFinishing() || quiet) {
                    return;
                }
                if (hangs) {
                    main.postDelayed(new Runnable() {
                        @Override public void run() {
                            AppsActivity.record(activity, "bg_hangs", "ok");
                            SystemClock.sleep(600_000);
                        }
                    }, 2000);
                    return;
                }
                AlarmManager alarms = activity.getSystemService(AlarmManager.class);
                alarms.setExact(AlarmManager.ELAPSED_REALTIME_WAKEUP, SystemClock.elapsedRealtime() + 4000, "background", new AlarmManager.OnAlarmListener() {
                    @Override public void onAlarm() {
                        if (!resumed) {
                            count(activity, 3, "bg_exact_alarms");
                        }
                    }
                }, main);
                alarms.setAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, System.currentTimeMillis() + 5000, PendingIntent.getBroadcast(activity, 21,
                        new Intent(ALARM).setPackage(activity.getPackageName()), PendingIntent.FLAG_IMMUTABLE));
            }

            @Override public void onActivitySaveInstanceState(Activity other, Bundle state) {}

            @Override public void onActivityDestroyed(Activity other) {
                count(other, 4, "bg_destroys");
            }
        });
        activity.getApplication().registerComponentCallbacks(new ComponentCallbacks2() {
            @Override public void onTrimMemory(int level) {
                trims += (trims.isEmpty() ? "" : ",") + level;
                AppsActivity.record(activity, "bg_trims", trims);
            }

            @Override public void onConfigurationChanged(Configuration now) {}

            @Override public void onLowMemory() {}
        });
        activity.registerReceiver(new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                if (!resumed) {
                    alarm(activity);
                }
            }
        }, new IntentFilter(ALARM), Context.RECEIVER_NOT_EXPORTED);
    }

    /** A reminder while nobody looks: a notification, and a screen that must not open by itself. */
    private static void alarm(final Activity activity) {
        ActivityManager.RunningAppProcessInfo state = new ActivityManager.RunningAppProcessInfo();
        ActivityManager.getMyMemoryState(state);
        AppsActivity.record(activity, "bg_importance", String.valueOf(state.importance));
        Intent open = new Intent(activity, AppsActivity.class).putExtra("background", "opened").addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
        activity.getSystemService(NotificationManager.class).notify(21, new Notification.Builder(activity, "background")
                .setSmallIcon(android.R.drawable.ic_dialog_info).setContentTitle("MARK reminder").setContentText("while hidden").setAutoCancel(true)
                .setContentIntent(PendingIntent.getActivity(activity, 22, open, PendingIntent.FLAG_IMMUTABLE)).build());
        final int created = counts[0];
        if (!new File(activity.getFilesDir(), "no-screen").exists()) {
            activity.startActivity(new Intent(activity, SecondActivity.class));
        }
        main.postDelayed(new Runnable() {
            @Override public void run() {
                AppsActivity.record(activity, "bg_refused", counts[0] == created && !resumed ? "ok" : "the screen opened");
                count(activity, 5, "bg_alarms");
            }
        }, 3000);
    }

    /** The user clicked the reminder: the screen that is there gets its intent. */
    static void opened(Activity activity, Intent intent) {
        AppsActivity.record(activity, "bg_clicked", "opened".equals(intent.getStringExtra("background")) ? "ok" : "without its extra");
    }
}
