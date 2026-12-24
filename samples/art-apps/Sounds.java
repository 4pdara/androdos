// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.app.AlarmManager;
import android.app.Application;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.database.Cursor;
import android.media.AudioAttributes;
import android.media.MediaPlayer;
import android.media.Ringtone;
import android.media.RingtoneManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.provider.Settings;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.ListView;
import android.widget.TextView;

import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;

/**
 * The device's sounds and an alarm clock (art/framework/SOUNDS-HOST.md), as
 * clock and chat apps use them: the defaults, the lists, playing, the pages of
 * Settings they send their user to, the sound picker, notification channels
 * with a sound of their own and without one, and an alarm that rings after the
 * user closed the window: once stopped by its notification's button, once by
 * opening the app. scripts/apps-windows-tests.py does the user's part and
 * reads what reached the output; "name=ok" (or what went wrong) in
 * files/apps.txt.
 */
final class Sounds {
    private static final String ALARM = "com.androdos.appsfixture.ALARM";
    private static final String STOP = "com.androdos.appsfixture.ALARM_STOP";
    private static final int ASKED = 60;  // request codes from here
    private static final int NOTE = 41;
    private static final int[] TYPES = {RingtoneManager.TYPE_ALARM, RingtoneManager.TYPE_RINGTONE, RingtoneManager.TYPE_NOTIFICATION};
    private static final String[] FIRST = {"Cesium", "Luna", "Titan"};
    private static final int[] COUNTS = {6, 3, 4};
    private static final String[] PAGES = {Settings.ACTION_REQUEST_SCHEDULE_EXACT_ALARM, Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,
            Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS, Settings.ACTION_MANAGE_APP_USE_FULL_SCREEN_INTENT, Settings.ACTION_APP_NOTIFICATION_SETTINGS};
    private static final int PICKER = ASKED + PAGES.length;
    private static final int PAGE = PICKER + 1;

    private static final Handler main = new Handler(Looper.getMainLooper());
    private static Activity activity;
    private static String refused = "";
    /** What the screen that opens next is for: the title to choose, or null to look only. */
    private static final List<String> choices = new ArrayList<>();
    private static int screens;
    private static boolean waiting;  // for the user to close the window
    private static boolean resumed;
    private static int alarms;
    private static MediaPlayer player;

    private Sounds() {}

    private interface Check {
        String run() throws Exception;
    }

    private static void check(String name, Check check) {
        String result;
        try {
            result = check.run();
        } catch (Throwable e) {
            result = String.valueOf(e);
        }
        AppsActivity.record(activity, name, result == null || result.isEmpty() ? "ok" : result);
    }

    static void start(Activity started) {
        activity = started;
        TextView view = new TextView(activity);
        view.setText("Sounds");
        activity.setContentView(view);
        activity.getApplication().registerActivityLifecycleCallbacks(new Screens());
        IntentFilter events = new IntentFilter(ALARM);
        events.addAction(STOP);
        activity.registerReceiver(new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                if (ALARM.equals(intent.getAction())) {
                    activity.startForegroundService(new Intent(activity, Notices.class).putExtra("alarm", true));
                } else {
                    stopped("alarm_stopped");
                }
            }
        }, events, Context.RECEIVER_NOT_EXPORTED);
        main.postDelayed(new Runnable() {
            @Override public void run() {
                answers();
                channels();
                play();
            }
        }, 1500);
    }

    // ---- What needs no user.

    private static void answers() {
        check("sounds_defaults", new Check() {
            @Override public String run() {
                String wrong = "";
                for (int i = 0; i < TYPES.length; i++) {
                    Uri now = RingtoneManager.getActualDefaultRingtoneUri(activity, TYPES[i]);
                    Uri standard = RingtoneManager.getDefaultUri(TYPES[i]);
                    String title = now == null ? null : RingtoneManager.getRingtone(activity, now).getTitle(activity);
                    String shown = RingtoneManager.getRingtone(activity, standard).getTitle(activity);
                    if (!FIRST[i].equals(title) || !shown.contains(FIRST[i]) || RingtoneManager.getDefaultType(standard) != TYPES[i]) {
                        wrong += now + " is " + title + ", the default is " + shown + "; ";
                    }
                }
                return wrong;
            }
        });
        check("sounds_lists", new Check() {
            @Override public String run() throws Exception {
                String wrong = "";
                for (int i = 0; i < TYPES.length; i++) {
                    RingtoneManager manager = new RingtoneManager(activity);
                    manager.setType(TYPES[i]);
                    Cursor cursor = manager.getCursor();
                    if (cursor.getCount() != COUNTS[i]) {
                        wrong += cursor.getCount() + " of type " + TYPES[i] + "; ";
                    }
                    boolean first = false;
                    for (int at = 0; cursor.moveToPosition(at); at++) {
                        Uri uri = manager.getRingtoneUri(at);
                        cursor.moveToPosition(at);
                        String title = cursor.getString(RingtoneManager.TITLE_COLUMN_INDEX);
                        first |= FIRST[i].equals(title);
                        Uri canonical = activity.getContentResolver().canonicalize(uri);
                        Uri back = canonical == null ? null : activity.getContentResolver().uncanonicalize(canonical);
                        if (title == null || title.isEmpty() || manager.getRingtonePosition(uri) != at || back == null || !ogg(uri)) {
                            wrong += uri + " " + title + " " + canonical + "; ";
                        }
                    }
                    wrong += first ? "" : "without " + FIRST[i] + "; ";
                }
                return wrong + (ogg(Settings.System.DEFAULT_ALARM_ALERT_URI) ? "" : "the default alarm cannot be read");
            }
        });
        check("sounds_allowed", new Check() {
            @Override public String run() {
                boolean battery = activity.getSystemService(PowerManager.class).isIgnoringBatteryOptimizations(activity.getPackageName());
                boolean exact = activity.getSystemService(AlarmManager.class).canScheduleExactAlarms();
                boolean screen = activity.getSystemService(NotificationManager.class).canUseFullScreenIntent();
                return battery && exact && screen ? null : "battery " + battery + " exact alarms " + exact + " full screen " + screen;
            }
        });
    }

    private static boolean ogg(Uri uri) throws Exception {
        try (InputStream in = activity.getContentResolver().openInputStream(uri)) {
            return in.read() == 'O' && in.read() == 'g' && in.read() == 'g' && in.read() == 'S';
        }
    }

    private static NotificationManager manager() {
        return activity.getSystemService(NotificationManager.class);
    }

    private static Notification.Builder note(String channel, String title) {
        return new Notification.Builder(activity, channel).setSmallIcon(android.R.drawable.ic_dialog_info).setContentTitle(title);
    }

    /** A channel with its own sound, one without any and one as it comes; and the alarm's, silent as clock apps make it. */
    private static void channels() {
        check("sounds_channels", new Check() {
            @Override public String run() {
                RingtoneManager sounds = new RingtoneManager(activity);
                sounds.setType(RingtoneManager.TYPE_NOTIFICATION);
                Uri own = null;
                for (int at = 0; at < sounds.getCursor().getCount(); at++) {
                    own = "Europa".equals(sounds.getRingtone(at).getTitle(activity)) ? sounds.getRingtoneUri(at) : own;
                }
                String[] ids = {"own", "mute", "plain", "alarm"};
                for (String id : ids) {
                    NotificationChannel channel = new NotificationChannel(id, "Channel " + id, NotificationManager.IMPORTANCE_HIGH);
                    if (!"plain".equals(id)) {
                        channel.setSound("own".equals(id) ? own : null, "own".equals(id) ? Notification.AUDIO_ATTRIBUTES_DEFAULT : null);
                    }
                    manager().createNotificationChannel(channel);
                }
                for (int i = 0; i < 3; i++) {
                    manager().notify(i + 1, note(ids[i], "MARK " + ids[i]).build());
                }
                Uri plain = manager().getNotificationChannel("plain").getSound();
                return own != null && own.equals(manager().getNotificationChannel("own").getSound()) && manager().getNotificationChannel("mute").getSound() == null
                        && Settings.System.DEFAULT_NOTIFICATION_URI.equals(plain) ? null : own + " " + plain;
            }
        });
    }

    // ---- Playing: a Ringtone, then a MediaPlayer on the default alarm's address.

    private static void play() {
        main.postDelayed(new Runnable() {
            @Override public void run() {
                final Ringtone sound = RingtoneManager.getRingtone(activity, RingtoneManager.getDefaultUri(RingtoneManager.TYPE_NOTIFICATION));
                sound.setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_NOTIFICATION).build());
                sound.play();
                final boolean played = sound.isPlaying();
                main.postDelayed(new Runnable() {
                    @Override public void run() {
                        final boolean plays = sound.isPlaying();
                        check("sounds_ringtone", new Check() {
                            @Override public String run() {
                                return played && !plays ? null : "played " + played + ", after its end " + plays;
                            }
                        });
                        sound.stop();
                        alarm();
                    }
                }, 5000);
            }
        }, 4000);  // the own channel's sound is over
    }

    private static MediaPlayer player(Uri sound, boolean loops) throws Exception {
        MediaPlayer made = new MediaPlayer();
        made.setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ALARM)
                .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build());
        made.setDataSource(activity, sound);
        made.setLooping(loops);
        made.prepare();
        return made;
    }

    private static void alarm() {
        try {
            final MediaPlayer alarm = player(Settings.System.DEFAULT_ALARM_ALERT_URI, false);
            alarm.start();
            main.postDelayed(new Runnable() {
                @Override public void run() {  // longer than the sound, which says itself (ANDROID_LOOP) that it goes round
                    boolean goes = alarm.isPlaying() && !alarm.isLooping();
                    alarm.release();
                    once(goes ? "ok" : "the alarm's sound ended");
                }
            }, 5000);
        } catch (Exception e) {
            AppsActivity.record(activity, "sounds_player", String.valueOf(e));
            ask(0);
        }
    }

    /** A sound without that mark plays once, and says that it is over. */
    private static void once(final String before) {
        try {
            final MediaPlayer once = player(Settings.System.DEFAULT_NOTIFICATION_URI, false);
            once.setOnCompletionListener(new MediaPlayer.OnCompletionListener() {
                @Override public void onCompletion(MediaPlayer mp) {
                    AppsActivity.record(activity, "sounds_player", before);
                    once.release();
                    ask(0);
                }
            });
            once.start();
        } catch (Exception e) {
            AppsActivity.record(activity, "sounds_player", String.valueOf(e));
            ask(0);
        }
    }

    // ---- The pages of Settings, then the picker.

    private static void ask(int page) {
        Intent intent = new Intent(PAGES[page]);
        if (PAGES[page].equals(Settings.ACTION_APP_NOTIFICATION_SETTINGS)) {
            intent.putExtra(Settings.EXTRA_APP_PACKAGE, activity.getPackageName());
        } else if (!PAGES[page].equals(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS)) {
            intent.setData(Uri.fromParts("package", activity.getPackageName(), null));
        }
        if (intent.resolveActivity(activity.getPackageManager()) == null) {
            refused += PAGES[page] + " has no page; ";
        }
        activity.startActivityForResult(intent, ASKED + page);
    }

    /** Whether the result was one of these. */
    static boolean result(int request, int result, final Intent data) {
        if (request < ASKED || request > PAGE) {
            return false;
        }
        if (request < PICKER) {
            refused += result == Activity.RESULT_OK ? "" : PAGES[request - ASKED] + " answered " + result + "; ";
            if (request + 1 < PICKER) {
                ask(request + 1 - ASKED);
                return true;
            }
            AppsActivity.record(activity, "sounds_asked", refused.isEmpty() ? "ok" : refused);
            choices.add("Drip");
            activity.startActivityForResult(new Intent(RingtoneManager.ACTION_RINGTONE_PICKER)
                    .putExtra(RingtoneManager.EXTRA_RINGTONE_TYPE, RingtoneManager.TYPE_ALARM)
                    .putExtra(RingtoneManager.EXTRA_RINGTONE_DEFAULT_URI, Settings.System.DEFAULT_ALARM_ALERT_URI)
                    .putExtra(RingtoneManager.EXTRA_RINGTONE_EXISTING_URI, Settings.System.DEFAULT_ALARM_ALERT_URI), PICKER);
            return true;
        }
        if (request == PICKER) {
            check("sounds_picked", new Check() {
                @Override public String run() {
                    Uri picked = data == null ? null : data.getParcelableExtra(RingtoneManager.EXTRA_RINGTONE_PICKED_URI, Uri.class);
                    String title = picked == null ? null : RingtoneManager.getRingtone(activity, picked).getTitle(activity);
                    return "Drip".equals(title) && alarmTitle().equals(FIRST[0]) ? null : picked + " is " + title + ", the default " + alarmTitle();
                }
            });
            choices.add(null);  // the page, which opens the picker, and is there again
            choices.add("Helium");
            choices.add(null);
            activity.startActivityForResult(new Intent(Settings.ACTION_SOUND_SETTINGS), PAGE);
            return true;
        }
        check("sounds_chosen", new Check() {
            @Override public String run() {
                return "Helium".equals(alarmTitle()) ? null : "the default alarm is " + alarmTitle();
            }
        });
        waiting = true;
        AppsActivity.record(activity, "sounds_ready", "1");  // the script closes the window
        return true;
    }

    private static String alarmTitle() {
        return RingtoneManager.getRingtone(activity, RingtoneManager.getActualDefaultRingtoneUri(activity, RingtoneManager.TYPE_ALARM)).getTitle(activity);
    }

    private static <T extends View> void collect(View root, Class<T> type, List<T> found) {
        if (type.isInstance(root)) {
            found.add(type.cast(root));
        }
        for (int i = 0; root instanceof ViewGroup && i < ((ViewGroup) root).getChildCount(); i++) {
            collect(((ViewGroup) root).getChildAt(i), type, found);
        }
    }

    /** The host's screen is in this process: chooses in it as its user would. */
    private static void use(final Activity screen) {
        final String choice = choices.remove(0);
        final List<ListView> lists = new ArrayList<>();
        final List<Button> buttons = new ArrayList<>();
        collect(screen.getWindow().getDecorView(), ListView.class, lists);
        collect(screen.getWindow().getDecorView(), Button.class, buttons);
        final ListView list = lists.isEmpty() ? null : lists.get(0);
        String wrong = list == null || !list.isFocused() ? "the list has not the focus; " : "";
        int row = choice == null ? 0 : -1;
        for (int i = 0; list != null && choice != null && i < list.getCount(); i++) {
            row = choice.contentEquals(String.valueOf(list.getItemAtPosition(i))) ? i : row;
        }
        wrong += choice != null && list != null && list.getCheckedItemPosition() < 0 ? "nothing is chosen at first; " : "";
        String name = "sounds_screen" + ++screens;
        if (list == null || row < 0 || buttons.isEmpty()) {
            AppsActivity.record(activity, name, wrong + "row " + row + ", " + buttons.size() + " buttons");
            return;
        }
        if (choice == null && choices.isEmpty()) {  // the page again: what it says now; the script leaves it with Escape
            String says = String.valueOf(list.getItemAtPosition(0));
            AppsActivity.record(activity, name, says.contains("Helium") && list.getCount() == 3 ? wrong.isEmpty() ? "ok" : wrong : says);
            return;
        }
        AppsActivity.record(activity, name, wrong.isEmpty() ? "ok" : wrong);
        list.performItemClick(list.getChildAt(row - list.getFirstVisiblePosition()), row, list.getItemIdAtPosition(row));
        if (choice != null) {
            main.postDelayed(new Runnable() {
                @Override public void run() {  // it was heard
                    buttons.get(buttons.size() - 1).performClick();
                }
            }, 2000);
        }
    }

    private static final class Screens implements Application.ActivityLifecycleCallbacks {
        @Override public void onActivityResumed(final Activity screen) {
            if (screen == activity) {
                resumed = true;
                return;
            }
            main.postDelayed(new Runnable() {
                @Override public void run() {
                    if (!choices.isEmpty() && !screen.isFinishing()) {
                        use(screen);
                    }
                }
            }, 1500);
        }

        @Override public void onActivityPaused(Activity screen) {
            resumed &= screen != activity;
        }

        @Override public void onActivityStopped(Activity screen) {
            if (screen == activity && waiting && !activity.isFinishing() && alarms < 2) {
                long at = System.currentTimeMillis() + 4000;
                activity.getSystemService(AlarmManager.class).setAlarmClock(new AlarmManager.AlarmClockInfo(at, null), PendingIntent.getBroadcast(activity, 51,
                        new Intent(ALARM).setPackage(activity.getPackageName()), PendingIntent.FLAG_IMMUTABLE));
            }
        }

        @Override public void onActivityCreated(Activity screen, Bundle state) {}
        @Override public void onActivityStarted(Activity screen) {}
        @Override public void onActivitySaveInstanceState(Activity screen, Bundle state) {}
        @Override public void onActivityDestroyed(Activity screen) {}
    }

    // ---- The alarm, as a clock app's service does it.

    static void ring(Service service) {
        final int number = ++alarms;
        Intent open = new Intent(service, AppsActivity.class).putExtra("alarm", number).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
        PendingIntent screen = PendingIntent.getActivity(service, 52, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        PendingIntent stop = PendingIntent.getBroadcast(service, 53, new Intent(STOP).setPackage(service.getPackageName()), PendingIntent.FLAG_IMMUTABLE);
        service.startForeground(NOTE, note("alarm", "MARK alarm " + number).setCategory(Notification.CATEGORY_ALARM).setOngoing(true)
                .setContentIntent(screen).setFullScreenIntent(screen, true)
                .addAction(new Notification.Action.Builder(null, "MARK stop", stop).build()).build());
        final boolean hidden = !resumed;
        try {
            player = player(Settings.System.DEFAULT_ALARM_ALERT_URI, true);
            player.start();
            service.getSystemService(Vibrator.class).vibrate(VibrationEffect.createWaveform(new long[] {500, 500}, 0));
        } catch (Exception e) {
            AppsActivity.record(activity, "alarm_rang" + number, String.valueOf(e));
            return;
        }
        main.postDelayed(new Runnable() {
            @Override public void run() {  // longer than the sound: it began again
                AppsActivity.record(activity, "alarm_rang" + number, hidden && !resumed && player != null && player.isPlaying() ? "ok"
                        : "hidden " + hidden + " " + !resumed + " plays " + (player != null && player.isPlaying()));
            }
        }, 5000);
    }

    /** The full screen intent, or a click: the alarm's screen. */
    static void opened(Intent intent) {
        AppsActivity.record(activity, "alarm_screen", String.valueOf(intent.getIntExtra("alarm", 0)));
        stopped("alarm_over");
    }

    private static void stopped(String key) {
        String state = player != null && player.isPlaying() ? "ok" : "was not ringing";
        if (player != null) {
            player.stop();
            player.release();
            player = null;
        }
        activity.getSystemService(Vibrator.class).cancel();
        activity.stopService(new Intent(activity, Notices.class));
        AppsActivity.record(activity, key, state);
    }
}
