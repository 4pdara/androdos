// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityThread;
import android.app.Application;
import android.content.pm.ApplicationInfo;
import android.media.AudioAttributes;
import android.media.Ringtone;
import android.media.RingtoneManager;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.MediaStore;
import android.provider.Settings;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Properties;

/**
 * The device's own sounds and which of them are the defaults
 * (art/framework/SOUNDS-HOST.md). The sounds are Android's
 * (frameworks/base data/sounds, art/framework/sounds-inputs.lock.json),
 * read-only under {@code /system/media/audio}; {@link HostMediaProvider} lists
 * them as its internal volume and {@link HostSettingsProvider} answers the
 * defaults ({@code Settings.System.ALARM_ALERT}, {@code NOTIFICATION_SOUND},
 * {@code RINGTONE}), so the original {@code RingtoneManager} works on both.
 *
 * <p>What the user chose ({@link HostSoundPicker}) is kept per app, in the
 * app's own host data ({@code .androdos/sounds}): a default, or the sound of
 * one notification channel. "None" is a choice too; then the default is null,
 * as on a phone.
 */
final class HostSounds {
    private static final String FOLDER = "/system/media/audio/";
    private static final String NONE = "none";
    private static final String CHANNEL = "channel.";

    /**
     * File, the title its own tag gives, its length in milliseconds. A sound's
     * place is its id in the media provider, which apps keep: new ones go at
     * the end.
     */
    private static final String[][] SOUNDS = {
        {"alarms/Alarm_Classic.ogg", "Cesium", "2070"},
        {"alarms/Alarm_Beep_03.ogg", "Beep-Beep-Beep Alarm", "2372"},
        {"alarms/Helium.ogg", "Helium", "2090"},
        {"alarms/Carbon.ogg", "Carbon", "3365"},
        {"alarms/Nudge.ogg", "Nudge", "6384"},
        {"alarms/Drip.ogg", "Drip", "8000"},
        {"ringtones/Luna.ogg", "Luna", "4857"},
        {"ringtones/Phobos.ogg", "Phobos", "4025"},
        {"ringtones/Ring_Synth_04.ogg", "Flutey Phone", "3683"},
        {"notifications/Titan.ogg", "Titan", "1020"},
        {"notifications/Europa.ogg", "Europa", "875"},
        {"notifications/Rhea.ogg", "Rhea", "810"},
        {"notifications/Elara.ogg", "Elara", "960"},
    };

    private static final Object LOCK = new Object();
    private static Properties chosen;
    private static final Object PLAYING = new Object();
    private static Ringtone playing;
    private static int playingFor;

    private HostSounds() {}

    static int count() {
        return SOUNDS.length;
    }

    /** {@code id}: from 1, as the media provider's. */
    static String path(int id) {
        return FOLDER + SOUNDS[id - 1][0];
    }

    static String title(int id) {
        return SOUNDS[id - 1][1];
    }

    static int milliseconds(int id) {
        return Integer.parseInt(SOUNDS[id - 1][2]);
    }

    /** RingtoneManager's type of it. */
    static int type(int id) {
        String file = SOUNDS[id - 1][0];
        return file.startsWith("alarms/") ? RingtoneManager.TYPE_ALARM
                : file.startsWith("ringtones/") ? RingtoneManager.TYPE_RINGTONE : RingtoneManager.TYPE_NOTIFICATION;
    }

    /** As the media provider canonicalizes it, which is what a phone keeps as a default. */
    static Uri uri(int id) {
        return canonical(Uri.withAppendedPath(MediaStore.Audio.Media.INTERNAL_CONTENT_URI, String.valueOf(id)), title(id));
    }

    static Uri canonical(Uri uri, String title) {
        return uri.buildUpon().appendQueryParameter(MediaStore.Audio.AudioColumns.TITLE, title).appendQueryParameter("canonical", "1").build();
    }

    // ---- The defaults.

    /** The setting that holds the default of this kind of sound. */
    static String setting(int type) {
        return (type & RingtoneManager.TYPE_RINGTONE) != 0 ? Settings.System.RINGTONE
                : (type & RingtoneManager.TYPE_NOTIFICATION) != 0 ? Settings.System.NOTIFICATION_SOUND
                : (type & RingtoneManager.TYPE_ALARM) != 0 ? Settings.System.ALARM_ALERT : null;
    }

    private static int first(String setting) {
        int type = Settings.System.RINGTONE.equals(setting) ? RingtoneManager.TYPE_RINGTONE
                : Settings.System.NOTIFICATION_SOUND.equals(setting) ? RingtoneManager.TYPE_NOTIFICATION
                : Settings.System.ALARM_ALERT.equals(setting) ? RingtoneManager.TYPE_ALARM : 0;
        for (int id = 1; id <= SOUNDS.length; id++) {
            if (type(id) == type && new File(path(id)).isFile()) {
                return id;
            }
        }
        return 0;
    }

    /** A system setting about sounds, or null when it is not one of them, unset, or the user chose none. */
    static String value(String setting) {
        if (setting == null) {
            return null;
        }
        if (setting.endsWith("_set")) {  // that there was a default before (RingtoneManager.ensureDefaultRingtones)
            return first(setting.substring(0, setting.length() - 4)) > 0 ? "1" : null;
        }
        int first = first(setting);
        String choice = choice(setting);
        return choice != null ? NONE.equals(choice) ? null : choice : first > 0 ? uri(first).toString() : null;
    }

    /** Whether the user chose this default. */
    static boolean chose(int type) {
        return choice(setting(type)) != null;
    }

    /** The user's choice of a default; null for none. */
    static void choose(int type, Uri uri) {
        String setting = setting(type);
        keep(setting, uri == null ? NONE : uri.toString());
        ActivityThread.currentApplication().getContentResolver().notifyChange(Settings.System.getUriFor(setting), null);
    }

    /** As if the user had never chosen. */
    static void forget(int type) {
        String setting = setting(type);
        keep(setting, null);
        ActivityThread.currentApplication().getContentResolver().notifyChange(Settings.System.getUriFor(setting), null);
    }

    /** The user's choice for a notification channel: {sound or null}; null when there is none. */
    static Uri[] ofChannel(String id) {
        String choice = choice(CHANNEL + id);
        return choice == null ? null : new Uri[] {NONE.equals(choice) ? null : Uri.parse(choice)};
    }

    static void chooseForChannel(String id, Uri uri) {
        keep(CHANNEL + id, uri == null ? NONE : uri.toString());
    }

    /** What {@code content://settings/system/alarm_alert} and its like stand for, to read. */
    static ParcelFileDescriptor open(Uri uri) throws FileNotFoundException {
        String name = uri.getLastPathSegment();
        String value = value(name != null && name.endsWith("_cache") ? name.substring(0, name.length() - 6) : name);
        if (value == null) {
            throw new FileNotFoundException("No default sound for " + uri);
        }
        return ActivityThread.currentApplication().getContentResolver().openFileDescriptor(Uri.parse(value), "r");
    }

    private static File file() {
        ApplicationInfo app = HostActivityLauncher.applicationInfo();
        return app == null || app.dataDir == null ? null : new File(new File(app.dataDir, ".androdos"), "sounds");
    }

    private static String choice(String key) {
        synchronized (LOCK) {
            File file = file();
            if (key == null || file == null) {
                return null;
            }
            if (chosen == null) {
                chosen = new Properties();
                if (file.isFile()) {
                    try (InputStream in = new FileInputStream(file)) {
                        chosen.load(in);
                    } catch (IOException | IllegalArgumentException e) {
                        HostLog.record("sounds.read " + e);
                    }
                }
            }
            return chosen.getProperty(key);
        }
    }

    private static void keep(String key, String value) {
        choice(key);  // reads the file first
        synchronized (LOCK) {
            File file = file();
            if (file == null || chosen == null) {
                return;
            }
            if (value == null) {
                chosen.remove(key);
            } else {
                chosen.setProperty(key, value);
            }
            File folder = file.getParentFile();
            try {
                if (!folder.isDirectory() && !folder.mkdirs()) {
                    throw new IOException("cannot create " + folder);
                }
                try (OutputStream out = new FileOutputStream(file)) {
                    chosen.store(out, null);
                }
            } catch (IOException e) {  // it holds for this run
                HostLog.record("sounds.write " + e);
            }
        }
    }

    // ---- A notification's own sound (NotificationManagerService and SystemUI's RingtonePlayer play it on a phone).

    /**
     * Whether Windows' own notification sound stands for it: the default
     * notification sound, while the user chose no other.
     */
    static boolean windows(Uri sound) {
        return Settings.System.DEFAULT_NOTIFICATION_URI.equals(sound) && !chose(RingtoneManager.TYPE_NOTIFICATION);
    }

    /** Plays the sound of notification {@code key}, once or until {@link #stop}; one at a time. */
    static void play(int key, Uri sound, AudioAttributes attributes, boolean insists) {
        Application app = ActivityThread.currentApplication();
        Ringtone next = null;
        try {
            next = app == null ? null : RingtoneManager.getRingtone(app, sound, null, attributes != null ? attributes
                    : new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_NOTIFICATION)
                            .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build());
        } catch (RuntimeException e) {  // never the app's failure
            HostLog.record("sounds.play " + e);
        }
        System.err.println("ANDRODOS_NOTIFICATION_SOUND key=" + key + " playing=" + (next != null) + " insists=" + insists);
        System.err.flush();
        synchronized (PLAYING) {
            if (playing != null) {
                playing.stop();
            }
            playing = next;
            playingFor = key;
            if (next != null) {
                next.setLooping(insists);
                next.play();
                if (!insists) {
                    release(next);
                }
            }
        }
    }

    /** A sound that is over gives its player back, as SystemUI's does; its notification may stay for days. */
    private static void release(final Ringtone sound) {
        new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(new Runnable() {
            @Override public void run() {
                synchronized (PLAYING) {
                    if (playing != sound) {
                        return;
                    }
                    if (sound.isPlaying()) {
                        release(sound);
                    } else {
                        sound.stop();
                        playing = null;
                    }
                }
            }
        }, 1000);
    }

    /** The notification went, or the user answered it. */
    static void stop(int key) {
        synchronized (PLAYING) {
            if (playing != null && playingFor == key) {
                playing.stop();
                playing = null;
            }
        }
    }
}
