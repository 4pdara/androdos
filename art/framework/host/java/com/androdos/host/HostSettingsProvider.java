// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;
import java.util.Collections;
import java.util.Locale;
import java.util.Map;
import java.util.TreeMap;

/**
 * The system settings provider ({@code settings} authority), which runs in
 * system_server on a device. The original {@code Settings.NameValueCache} reads
 * through {@link #call}. A {@code GET_*} of a setting AndroDos does not
 * define answers "unset" and the caller uses its own default. The defined
 * ones are AOSP's own defaults (SettingsProvider res/values/defaults.xml,
 * android-16.0.0_r1), loaded the way its DatabaseHelper loads them: a fixed
 * display brightness of def_screen_brightness (102 of 255) in manual mode
 * (def_screen_brightness_automatic_mode false). The brightness-reading apps
 * (Aves, through Flutter's screen brightness plugin) need it: an unset
 * screen_brightness throws SettingNotFoundException. The same holds for what
 * {@link #defaults} lists: the settings apps read most, whose getters throw or
 * return null when they are unset. They say what is so here: no developer
 * options and no adb, no airplane mode, a set-up device in ring mode without a
 * battery saver. An app may not write
 * system settings through this path: {@code PUT_*} and {@code DELETE_*} are
 * refused.
 *
 * <p>Two secure settings every device answers are defined too, because apps
 * use them without a null check (matrix run 49553061531,
 * docs/validation/app-crash-triage-2026-12-15.md):
 * <ul>
 * <li>{@code default_input_method} and {@code enabled_input_methods}: the
 * host's input method ({@link HostInputMethodManager#IME_ID}), the only one
 * installed (KISS lower-cases it in onResume).</li>
 * <li>{@code android_id}: on Android 8 and later a 64-bit value, 16 lower-case
 * hex digits, that differs per app and stays the same across runs. Android
 * derives it in system_server from a device secret, the app's signing key
 * and the user; AndroDos keeps one random value per app in the app's own
 * host data ({@code .androdos/android_id} under its data directory), so apps
 * cannot link their IDs to each other. Unlike a device, clearing the app's
 * data also clears it (Librera hashes it in Application.onCreate).</li>
 * <li>{@code location_mode}: high accuracy (3) while the PC's location is
 * on, else off (0) ({@link HostLocationManager#mode}); older apps read it
 * instead of LocationManager.isLocationEnabled.</li>
 * <li>{@code tts_default_synth}, {@code tts_default_rate} and
 * {@code tts_default_pitch}: the one text to speech engine
 * ({@link HostTextToSpeech}) at its own rate and pitch.
 * {@code tts_default_locale} is unset: the system's language.</li>
 * </ul>
 *
 * <p>The default alarm, notification and ringtone sounds are those of
 * {@link HostSounds}: Android's own until the user chooses another. A default's
 * URI can be read as the sound itself.
 */
final class HostSettingsProvider extends ContentProvider {
    static final String AUTHORITY = "settings";
    private final Map<String, String> global = Collections.synchronizedMap(new TreeMap<String, String>());
    private final Map<String, String> secure = Collections.synchronizedMap(new TreeMap<String, String>());
    private final Map<String, String> system = Collections.synchronizedMap(new TreeMap<String, String>());

    @Override
    public boolean onCreate() {
        system.put("screen_brightness", "102");
        system.put("screen_brightness_mode", "0");
        secure.put("default_input_method", HostInputMethodManager.IME_ID);
        secure.put("enabled_input_methods", HostInputMethodManager.IME_ID);
        secure.put(android.provider.Settings.Secure.TTS_DEFAULT_SYNTH, HostTextToSpeech.PACKAGE);
        secure.put(android.provider.Settings.Secure.TTS_DEFAULT_RATE, "100");
        secure.put(android.provider.Settings.Secure.TTS_DEFAULT_PITCH, "100");
        defaults(global, "adb_enabled", "0", "development_settings_enabled", "0", "airplane_mode_on", "0",
                "airplane_mode_radios", "cell,bluetooth,uwb,wifi,wimax", "auto_time", "1", "auto_time_zone", "1", "wifi_on", "1",
                "mobile_data", "0", "data_roaming", "0", "device_provisioned", "1", "device_name", "AndroDos",
                "window_animation_scale", "1.0", "transition_animation_scale", "1.0", "animator_duration_scale", "1.0",
                "mode_ringer", "2", "zen_mode", "0", "low_power", "0", "stay_on_while_plugged_in", "0",
                "heads_up_notifications_enabled", "1", "always_finish_activities", "0", "wifi_sleep_policy", "2");
        defaults(secure, "accessibility_enabled", "0", "touch_exploration_enabled", "0", "speak_password", "0",
                "high_text_contrast_enabled", "0", "accessibility_display_inversion_enabled", "0",
                "accessibility_display_daltonizer_enabled", "0", "user_setup_complete", "1", "install_non_market_apps", "1",
                "long_press_timeout", "400", "multi_press_timeout", "300",
                "navigation_mode", "0", "lock_screen_show_notifications", "1", "lock_screen_allow_private_notifications", "1",
                "screensaver_enabled", "0", "mock_location", "0");
        defaults(system, "accelerometer_rotation", "1", "user_rotation", "0", "font_scale", "1.0", "screen_off_timeout", "60000",
                "haptic_feedback_enabled", "1", "vibrate_when_ringing", "0", "sound_effects_enabled", "0", "dtmf_tone", "0",
                "lockscreen_sounds_enabled", "0", "show_password", "1",
                "auto_caps", "1", "auto_punctuate", "1", "auto_replace", "1", "pointer_speed", "0");
        return true;
    }

    private static void defaults(Map<String, String> table, String... namesAndValues) {
        for (int i = 0; i < namesAndValues.length; i += 2) {
            table.put(namesAndValues[i], namesAndValues[i + 1]);
        }
    }

    @Override
    public Bundle call(String method, String name, Bundle extras) {
        HostLog.record("settings.call " + method + " " + name);
        Map<String, String> table;
        if ("GET_global".equals(method)) {
            table = global;
        } else if ("GET_secure".equals(method)) {
            table = secure;
        } else if ("GET_system".equals(method)) {
            table = system;
        } else if ("GET_config".equals(method)) {
            table = null;
        } else if (method != null && (method.startsWith("PUT_") || method.startsWith("DELETE_")
                || method.startsWith("RESET_") || method.startsWith("SET_ALL_"))) {
            throw new SecurityException("AndroDos does not let apps change system settings");
        } else {
            return null;
        }
        Bundle result = new Bundle();
        String value = table == null ? null : table.get(name);
        if (value == null && table == secure && "android_id".equals(name)) {
            value = androidId();
        }
        if (value == null && table == secure && "location_mode".equals(name)) {
            value = HostLocationManager.mode();
        }
        if (value == null && table == global && "bluetooth_on".equals(name)) {
            value = HostBluetooth.enabled() ? "1" : "0";
        }
        if (value == null && table == system) {
            value = HostSounds.value(name);
        }
        result.putString("value", value);
        return result;
    }

    private static final Object ANDROID_ID_LOCK = new Object();
    private static String androidId;

    /** This app's android_id (see the class comment), made once and kept in its host data. */
    static String androidId() {
        synchronized (ANDROID_ID_LOCK) {
            if (androidId != null) {
                return androidId;
            }
            android.content.pm.ApplicationInfo app = HostActivityLauncher.applicationInfo();
            if (app == null || app.dataDir == null) {
                return null;  // before the app is prepared: unset, as for any undefined setting
            }
            File file = new File(new File(app.dataDir, ".androdos"), "android_id");
            try {
                if (file.isFile()) {
                    // FileInputStream, not java.nio.file: its UnixNativeDispatcher
                    // natives are not in the engine yet.
                    byte[] buffer = new byte[64];
                    int length;
                    try (FileInputStream in = new FileInputStream(file)) {
                        length = Math.max(0, in.read(buffer));
                    }
                    String kept = new String(buffer, 0, length, StandardCharsets.US_ASCII).trim();
                    if (kept.matches("[0-9a-f]{16}")) {
                        androidId = kept;
                        return androidId;
                    }
                }
                byte[] bytes = new byte[8];
                new SecureRandom().nextBytes(bytes);
                StringBuilder hex = new StringBuilder(16);
                for (byte b : bytes) {
                    hex.append(String.format(Locale.ROOT, "%02x", b & 0xff));
                }
                File dir = file.getParentFile();
                if (!dir.isDirectory() && !dir.mkdirs()) {
                    throw new java.io.IOException("cannot create " + dir);
                }
                try (FileOutputStream out = new FileOutputStream(file)) {
                    out.write(hex.toString().getBytes(StandardCharsets.US_ASCII));
                    out.getFD().sync();
                }
                androidId = hex.toString();
                HostLog.record("settings.android_id created");
                return androidId;
            } catch (java.io.IOException | RuntimeException e) {
                HostLog.record("settings.android_id failed " + e);
                return null;
            }
        }
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
        HostLog.record("settings.query " + uri);
        return null;
    }

    @Override
    public android.os.ParcelFileDescriptor openFile(Uri uri, String mode) throws java.io.FileNotFoundException {
        if (!"r".equals(mode)) {
            throw new java.io.FileNotFoundException("The default sounds are read-only");
        }
        return HostSounds.open(uri);
    }

    @Override
    public String getType(Uri uri) {
        return null;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new SecurityException("AndroDos does not let apps change system settings");
    }

    @Override
    public int delete(Uri uri, String selection, String[] selectionArgs) {
        throw new SecurityException("AndroDos does not let apps change system settings");
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        throw new SecurityException("AndroDos does not let apps change system settings");
    }
}
