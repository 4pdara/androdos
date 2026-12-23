// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.Manifest;
import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.service.notification.StatusBarNotification;
import android.widget.TextView;

import java.util.Arrays;

/**
 * An app's notifications (art/framework/ACTIVITY-HOST.md, "Notifications"):
 * none before the user agreed; then what a chat app does (a message, more of
 * it, a click that opens it), a transfer that goes on, one in a silent and one
 * in a blocked channel, one of a foreground service; and the user's switch.
 * scripts/apps-windows-tests.py answers, clicks and looks from outside; each
 * step writes "name=ok" (or what went wrong) to files/apps.txt.
 */
public final class Notices extends Service {
    static final int DISMISSED = 31;
    static final int ALLOWED = 32;
    private static final String PERMISSION = Manifest.permission.POST_NOTIFICATIONS;
    private static final String SWIPED = "com.androdos.appsfixture.SWIPED";
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static boolean clicked;

    static void start(final Activity activity) {
        TextView view = new TextView(activity);
        view.setText("Notices");
        activity.setContentView(view);
        NotificationManager manager = activity.getSystemService(NotificationManager.class);
        manager.createNotificationChannel(channel("chat", NotificationManager.IMPORTANCE_HIGH));
        manager.createNotificationChannel(channel("quiet", NotificationManager.IMPORTANCE_LOW));
        manager.createNotificationChannel(channel("off", NotificationManager.IMPORTANCE_NONE));
        activity.registerReceiver(new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                record(activity, "notices_dismissed", ids(activity, "2"));
                record(activity, "notices_end", "");
            }
        }, new IntentFilter(SWIPED), Context.RECEIVER_NOT_EXPORTED);
        main.postDelayed(new Runnable() {
            @Override public void run() {
                activity.getSystemService(NotificationManager.class).notify(9, note(activity, "chat", "MARK too early", "").build());
                record(activity, "notices_unasked", allowed(activity, false));
                activity.requestPermissions(new String[] {PERMISSION}, DISMISSED);
            }
        }, 1500);
    }

    private static NotificationChannel channel(String id, int importance) {
        return new NotificationChannel(id, "Channel " + id, importance);
    }

    private static Notification.Builder note(Context context, String channel, String title, String text) {
        return new Notification.Builder(context, channel).setSmallIcon(android.R.drawable.ic_dialog_info).setContentTitle(title).setContentText(text);
    }

    private static void record(Activity activity, String key, String problem) {
        AppsActivity.record(activity, key, problem.isEmpty() ? "ok" : problem);
    }

    private static String allowed(Activity activity, boolean want) {
        boolean held = activity.checkSelfPermission(PERMISSION) == PackageManager.PERMISSION_GRANTED;
        boolean enabled = activity.getSystemService(NotificationManager.class).areNotificationsEnabled();
        return held == want && enabled == want ? "" : "held=" + held + " enabled=" + enabled;
    }

    /** Empty when these are the app's active notifications. */
    private static String ids(Activity activity, String want) {
        StatusBarNotification[] active = activity.getSystemService(NotificationManager.class).getActiveNotifications();
        int[] ids = new int[active.length];
        for (int i = 0; i < ids.length; i++) {
            ids[i] = active[i].getId();
        }
        Arrays.sort(ids);
        String found = Arrays.toString(ids).replaceAll("[\\[\\] ]", "");
        return found.equals(want) ? "" : "active " + found + ", not " + want;
    }

    static void result(final Activity activity, int request, int[] results) {
        if (request == DISMISSED) {  // closed without an answer: may ask again
            record(activity, "notices_closed", allowed(activity, false) + (results.length == 1 && results[0] == PackageManager.PERMISSION_DENIED ? "" : "granted"));
            activity.requestPermissions(new String[] {PERMISSION}, ALLOWED);
            return;
        }
        record(activity, "notices_allowed", allowed(activity, true) + (results.length == 1 && results[0] == PackageManager.PERMISSION_GRANTED ? "" : "refused"));
        final NotificationManager manager = activity.getSystemService(NotificationManager.class);
        Intent open = new Intent(activity, AppsActivity.class).putExtra("notice", "opened").addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
        final Notification.Builder chat = note(activity, "chat", "MARK <b>one</b> & \"two\"", "שלום ראשון").setAutoCancel(true)
                .setContentIntent(PendingIntent.getActivity(activity, 1, open, PendingIntent.FLAG_IMMUTABLE));
        manager.notify("chat", 1, chat.build());
        manager.notify(2, note(activity, "quiet", "MARK transfer", "").setOngoing(true).setProgress(10, 3, false).build());
        manager.notify(3, note(activity, "off", "MARK blocked channel", "").build());
        manager.notify(4, note(activity, "none", "MARK no channel", "").build());
        manager.notify(5, note(activity, "quiet", "MARK taken back", "").build());
        char[] much = new char[100000];
        Arrays.fill(much, 'x');
        manager.notify(6, note(activity, "chat", "MARK long " + new String(much), new String(much))
                .setDeleteIntent(PendingIntent.getBroadcast(activity, 2, new Intent(SWIPED).setPackage(activity.getPackageName()), PendingIntent.FLAG_IMMUTABLE)).build());
        activity.startForegroundService(new Intent(activity, Notices.class));
        main.postDelayed(new Runnable() {
            @Override public void run() {
                manager.cancel(7);  // a service's, which only its service can take away
                String wrong = ids(activity, "1,2,5,6,7");
                manager.cancel(5);
                activity.stopService(new Intent(activity, Notices.class));
                chat.setContentTitle("MARK <b>one</b> & \"two\" again").setContentText("שלום שני\u202e\u0007\nand a second line");
                manager.notify("chat", 1, chat.build());
                record(activity, "notices_posted", wrong);
            }
        }, 4000);
        main.postDelayed(new Runnable() {
            @Override public void run() {
                record(activity, "notices_updated", ids(activity, "1,2,6"));
            }
        }, 8000);
    }

    /** The user clicked the chat's notification: the running screen gets its intent. */
    static void opened(final Activity activity, Intent intent) {
        record(activity, "notices_clicked", ("opened".equals(intent.getStringExtra("notice")) && !clicked ? "" : "twice, or without its extra; ") + ids(activity, "2,6"));
        clicked = true;
        switchedOff(activity, 240);
    }

    /** The user turns the app's notifications off in the manager while it runs, and on again. */
    private static void switchedOff(final Activity activity, final int tries) {
        main.postDelayed(new Runnable() {
            @Override public void run() {
                NotificationManager manager = activity.getSystemService(NotificationManager.class);
                if (tries > 0 && manager.areNotificationsEnabled()) {
                    switchedOff(activity, tries - 1);
                    return;
                }
                record(activity, "notices_off", allowed(activity, false));
                manager.notify(8, note(activity, "chat", "MARK while off", "").build());
            }
        }, 500);
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int id) {
        if (intent != null && intent.hasExtra("alarm")) {
            Sounds.ring(this);
            return START_NOT_STICKY;
        }
        startForeground(7, note(this, "quiet", "MARK service", "").build());
        return START_NOT_STICKY;
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
