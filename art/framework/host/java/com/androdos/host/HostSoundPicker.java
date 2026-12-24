// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.Activity;
import android.app.NotificationChannel;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.ResolveInfo;
import android.media.AudioAttributes;
import android.media.Ringtone;
import android.media.RingtoneManager;
import android.net.Uri;
import android.os.Bundle;
import android.provider.Settings;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.SimpleAdapter;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Choosing a sound (art/framework/SOUNDS-HOST.md), over the original
 * {@code RingtoneManager}: what com.android.soundpicker and the sound page of
 * Settings do on a device. It runs in the app's process as one of its
 * activities, as {@link HostDocumentPicker} does, and answers
 * <ul>
 * <li>{@code RingtoneManager.ACTION_RINGTONE_PICKER}: a list with "Default" and
 * "None" where the app wants them; a sound plays when it is chosen; the result
 * is {@code EXTRA_RINGTONE_PICKED_URI}, null for none;</li>
 * <li>{@code Settings.ACTION_SOUND_SETTINGS}: the default alarm, notification
 * and ringtone sounds of this app ({@link HostSounds});</li>
 * <li>{@code Settings.ACTION_CHANNEL_NOTIFICATION_SETTINGS}, once the app may
 * show notifications: the sound of that channel.</li>
 * </ul>
 */
public final class HostSoundPicker extends Activity {
    /** Of the sound page, for one default. */
    private static final String CHOOSE = "com.androdos.host.CHOOSE_SOUND";
    private static final String SELECTED = "selected";

    /** What a row stands for: a place in the manager's cursor, or one of these. */
    private static final int DEFAULT = -1;
    private static final int NONE = -2;
    private static final int WINDOWS = -3;

    private int type;
    private Uri existing;
    private Uri standard;
    private String channel;
    private RingtoneManager sounds;
    private android.database.Cursor cursor;  // of sounds, closed with the page
    private Ringtone standardSound;
    private ListView list;
    private final List<Integer> rows = new ArrayList<>();

    /** Whether the host answers this intent (only when the app has no activity for it). */
    static boolean handles(Intent intent) {
        String action = intent == null ? null : intent.getAction();
        return RingtoneManager.ACTION_RINGTONE_PICKER.equals(action) || Settings.ACTION_SOUND_SETTINGS.equals(action) || CHOOSE.equals(action)
                || Settings.ACTION_CHANNEL_NOTIFICATION_SETTINGS.equals(action) && channel(intent) != null && HostNotifications.enabled();
    }

    /** The picker as one of the app's activities (same package and process). */
    static ResolveInfo resolveInfo(ApplicationInfo app) {
        ResolveInfo resolved = HostDocumentPicker.resolveInfo(app);
        resolved.activityInfo.name = HostSoundPicker.class.getName();
        return resolved;
    }

    private static NotificationChannel channel(Intent intent) {
        return HostNotificationManager.get().getNotificationChannel(null, 0, null, intent.getStringExtra(Settings.EXTRA_CHANNEL_ID));
    }

    private static String text(String key) {
        String language = Locale.getDefault().getLanguage();
        boolean hebrew = "iw".equals(language) || "he".equals(language);
        boolean french = "fr".equals(language);
        switch (key) {
            case "title": return hebrew ? "צלילים" : french ? "Sons" : "Sounds";
            case "note": return hebrew ? "לאפליקציה הזו בלבד. את עוצמת הקול קובעים ב‑Windows."
                    : french ? "Pour cette application uniquement. Le volume se règle dans Windows."
                    : "For this app only. Set the volume in Windows.";
            case "alarm": return hebrew ? "צליל השעון המעורר" : french ? "Son de l’alarme" : "Alarm sound";
            case "notification": return hebrew ? "צליל ההתראות" : french ? "Son des notifications" : "Notification sound";
            case "ringtone": return hebrew ? "צלצול" : french ? "Sonnerie" : "Ringtone";
            case "windows": return hebrew ? "הצליל של Windows" : french ? "Son de Windows" : "Windows’ own sound";
            case "ok": return hebrew ? "אישור" : "OK";
            case "close": return hebrew ? "סגירה" : french ? "Fermer" : "Close";
            default: return key;
        }
    }

    private int dp(float value) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, value, getResources().getDisplayMetrics());
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        Intent intent = getIntent();
        HostLog.record("sounds.start " + intent.getAction());
        if (Settings.ACTION_SOUND_SETTINGS.equals(intent.getAction())) {
            page(text("title"), text("note"), button(text("close"), RESULT_OK));
            list.setOnItemClickListener(new AdapterView.OnItemClickListener() {
                @Override public void onItemClick(AdapterView<?> parent, View view, int position, long id) {
                    startActivity(new Intent(CHOOSE).putExtra(RingtoneManager.EXTRA_RINGTONE_TYPE, TYPES[position]));
                }
            });
            return;
        }
        type = intent.getIntExtra(RingtoneManager.EXTRA_RINGTONE_TYPE, RingtoneManager.TYPE_RINGTONE);
        existing = intent.getParcelableExtra(RingtoneManager.EXTRA_RINGTONE_EXISTING_URI, Uri.class);
        boolean withDefault = intent.getBooleanExtra(RingtoneManager.EXTRA_RINGTONE_SHOW_DEFAULT, true);
        boolean withNone = intent.getBooleanExtra(RingtoneManager.EXTRA_RINGTONE_SHOW_SILENT, true);
        standard = intent.getParcelableExtra(RingtoneManager.EXTRA_RINGTONE_DEFAULT_URI, Uri.class);
        CharSequence title = intent.getCharSequenceExtra(RingtoneManager.EXTRA_RINGTONE_TITLE);
        if (CHOOSE.equals(intent.getAction())) {
            existing = RingtoneManager.getActualDefaultRingtoneUri(this, type);
            withDefault = false;
        } else if (Settings.ACTION_CHANNEL_NOTIFICATION_SETTINGS.equals(intent.getAction())) {
            NotificationChannel of = channel(intent);
            if (of == null) {  // deleted meanwhile
                finish();
                return;
            }
            type = RingtoneManager.TYPE_NOTIFICATION;
            channel = of.getId();
            existing = of.getSound();
            title = of.getName();
        }
        if (standard == null) {
            standard = RingtoneManager.getDefaultUri(type);
        }
        sounds = new RingtoneManager((Context) this);
        sounds.setType(type);
        List<String> labels = new ArrayList<>();
        if (CHOOSE.equals(intent.getAction()) && type == RingtoneManager.TYPE_NOTIFICATION) {
            add(labels, WINDOWS, text("windows"));
        }
        if (withDefault) {
            add(labels, DEFAULT, Ringtone.getTitle(this, standard, true, true));
        }
        if (withNone) {
            add(labels, NONE, getString(com.android.internal.R.string.ringtone_silent));
        }
        // Once: every getCursor() asks for the sounds again, and starts before the first.
        cursor = sounds.getCursor();
        for (int i = 0; i < cursor.getCount(); i++) {
            cursor.moveToPosition(i);
            add(labels, i, cursor.getString(RingtoneManager.TITLE_COLUMN_INDEX));
        }
        page(title != null ? title : getString(type == RingtoneManager.TYPE_ALARM ? com.android.internal.R.string.ringtone_picker_title_alarm
                : type == RingtoneManager.TYPE_NOTIFICATION ? com.android.internal.R.string.ringtone_picker_title_notification
                : com.android.internal.R.string.ringtone_picker_title), null,
                button(getString(android.R.string.cancel), RESULT_CANCELED), button(text("ok"), RESULT_OK));
        list.setChoiceMode(ListView.CHOICE_MODE_SINGLE);
        list.setAdapter(new ArrayAdapter<>(this, android.R.layout.simple_list_item_single_choice, labels));
        list.setOnItemClickListener(new AdapterView.OnItemClickListener() {
            @Override public void onItemClick(AdapterView<?> parent, View view, int position, long id) {
                hear(rows.get(position));
            }
        });
        int selected = state != null ? state.getInt(SELECTED, -1) : rows.indexOf(row());
        if (selected >= 0) {
            list.setItemChecked(selected, true);
            list.setSelection(selected);
        }
        list.requestFocus();
    }

    private static final int[] TYPES = {RingtoneManager.TYPE_ALARM, RingtoneManager.TYPE_NOTIFICATION, RingtoneManager.TYPE_RINGTONE};
    private static final String[] NAMES = {"alarm", "notification", "ringtone"};

    /** The sound page: what each default is now. */
    @Override
    protected void onResume() {
        super.onResume();
        if (sounds != null || list == null) {
            return;
        }
        List<Map<String, String>> items = new ArrayList<>();
        for (int i = 0; i < TYPES.length; i++) {
            Map<String, String> item = new HashMap<>();
            item.put("name", text(NAMES[i]));
            item.put("sound", TYPES[i] == RingtoneManager.TYPE_NOTIFICATION && !HostSounds.chose(TYPES[i]) ? text("windows")
                    : Ringtone.getTitle(this, RingtoneManager.getActualDefaultRingtoneUri(this, TYPES[i]), true, true));
            items.add(item);
        }
        list.setAdapter(new SimpleAdapter(this, items, android.R.layout.simple_list_item_2, new String[] {"name", "sound"},
                new int[] {android.R.id.text1, android.R.id.text2}));
        list.requestFocus();
    }

    private void page(CharSequence title, CharSequence note, Button... choices) {
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setPadding(dp(24), dp(16), dp(24), dp(16));
        TextView heading = new TextView(this);
        heading.setText(title);
        heading.setTextSize(TypedValue.COMPLEX_UNIT_SP, 22);
        heading.setAccessibilityHeading(true);
        layout.addView(heading);
        setTitle(title);
        if (note != null) {
            TextView below = new TextView(this);
            below.setText(note);
            below.setPadding(0, dp(8), 0, dp(8));
            layout.addView(below);
        }
        list = new ListView(this);
        layout.addView(list, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));
        LinearLayout buttons = new LinearLayout(this);
        buttons.setGravity(Gravity.END);
        for (Button choice : choices) {
            buttons.addView(choice);
        }
        layout.addView(buttons);
        setContentView(layout);
    }

    private Button button(CharSequence label, final int result) {
        Button button = new Button(this);
        button.setText(label);
        button.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) {
                if (result == RESULT_OK && sounds != null) {
                    chosen();
                } else {
                    setResult(result);
                }
                finish();
            }
        });
        return button;
    }

    private void add(List<String> labels, int row, String label) {
        rows.add(row);
        labels.add(label);
    }

    /** The row of the sound there is now. */
    private int row() {
        if (rows.contains(WINDOWS) && !HostSounds.chose(type)) {
            return WINDOWS;
        }
        if (existing == null) {
            return NONE;
        }
        if (existing.equals(standard) || RingtoneManager.isDefault(existing)) {
            return DEFAULT;
        }
        int position = sounds.getRingtonePosition(existing);
        if (position < 0) {  // an app may keep it without its title
            Uri canonical = getContentResolver().canonicalize(existing);
            position = canonical == null ? -1 : sounds.getRingtonePosition(canonical);
        }
        return position < 0 ? Integer.MIN_VALUE : position;
    }

    /** Plays what was chosen, instead of what was playing. */
    private void hear(int row) {
        silence();
        Ringtone sound = null;
        if (row >= 0) {
            sound = sounds.getRingtone(row);
        } else if (row == DEFAULT) {
            sound = standardSound = RingtoneManager.getRingtone(this, standard);
            if (sound != null) {
                sound.setStreamType(sounds.inferStreamType());
            }
        }
        if (sound == null) {
            return;
        }
        int flags = getIntent().getIntExtra(RingtoneManager.EXTRA_RINGTONE_AUDIO_ATTRIBUTES_FLAGS, 0);
        if (flags != 0) {
            sound.setAudioAttributes(new AudioAttributes.Builder(sound.getAudioAttributes()).setFlags(flags).build());
        }
        sound.play();
    }

    private void silence() {
        if (sounds != null) {
            sounds.stopPreviousRingtone();
        }
        if (standardSound != null) {
            standardSound.stop();
            standardSound = null;
        }
    }

    private void chosen() {
        int position = list.getCheckedItemPosition();
        int row = position < 0 ? Integer.MIN_VALUE : rows.get(position);
        Uri uri = row >= 0 ? sounds.getRingtoneUri(row) : row == DEFAULT ? standard : row == NONE ? null : existing;
        HostLog.record("sounds.chosen " + (row >= 0 ? "sound" : row == DEFAULT ? "default" : row == NONE ? "none" : row == WINDOWS ? "windows" : "unchanged"));
        if (channel != null) {
            if (position >= 0) {
                HostNotificationManager.get().chooseSound(channel, uri);
            }
        } else if (CHOOSE.equals(getIntent().getAction())) {
            if (row == WINDOWS) {
                HostSounds.forget(type);
            } else if (position >= 0) {
                HostSounds.choose(type, uri);
            }
        }
        setResult(RESULT_OK, new Intent().putExtra(RingtoneManager.EXTRA_RINGTONE_PICKED_URI, uri));
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        if (sounds != null && list != null) {
            state.putInt(SELECTED, list.getCheckedItemPosition());
        }
    }

    @Override
    protected void onStop() {
        super.onStop();
        silence();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (cursor != null) {
            cursor.close();
        }
    }
}
