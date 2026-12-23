// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.Manifest;
import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.ContentProviderOperation;
import android.content.ContentProviderResult;
import android.content.ContentResolver;
import android.content.ContentUris;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.database.ContentObserver;
import android.database.Cursor;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.provider.CalendarContract;
import android.provider.CalendarContract.Attendees;
import android.provider.CalendarContract.CalendarAlerts;
import android.provider.CalendarContract.CalendarCache;
import android.provider.CalendarContract.CalendarEntity;
import android.provider.CalendarContract.Colors;
import android.provider.CalendarContract.EventDays;
import android.provider.CalendarContract.Events;
import android.provider.CalendarContract.ExtendedProperties;
import android.provider.CalendarContract.Instances;
import android.provider.CalendarContract.Reminders;
import android.text.format.Time;

import java.time.ZoneId;
import java.time.ZonedDateTime;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * A calendar app (art/framework/CALENDAR-HOST.md): the permission before and
 * after the request, a calendar on the device only, events as such an app
 * writes and reads them, their repetition over a change of the clock, an
 * observer, and a reminder's broadcast. The run after it ("again") finds all
 * of it, and gets a reminder set in the run before without asking for anything.
 */
final class Calendars {
    static final int REQUEST = 60;
    private static final String[] NAMES = {Manifest.permission.READ_CALENDAR, Manifest.permission.WRITE_CALENDAR};
    private static final Uri CALENDARS = CalendarContract.Calendars.CONTENT_URI;
    private static final String ACCOUNT = "MARK own calendar";
    private static final String ZONE = "America/New_York";  // its clock goes forward on 14 March 2027
    private static final long MINUTE = 60_000, HOUR = 60 * MINUTE;
    private static long calendar, single;

    private Calendars() {}

    private interface Check {
        String run() throws Exception;
    }

    private static void check(Context context, String name, Check check) {
        String result;
        try {
            result = check.run();
        } catch (Throwable e) {
            result = String.valueOf(e);
        }
        AppsActivity.record(context, "cal_" + name, result == null ? "ok" : result);
    }

    private static boolean held(Context context, String permission) {
        return context.checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
    }

    static void start(final Activity activity, final boolean again) {
        if (again) {
            check(activity, "kept_permission", new Check() {
                @Override public String run() {
                    return held(activity, NAMES[0]) && held(activity, NAMES[1]) ? null : "not held";
                }
            });
            AppsActivity.record(activity, "cal_waits", "1");  // for the reminder, which nothing here asks for
            new Handler(Looper.getMainLooper()).postDelayed(new Runnable() {
                @Override public void run() {
                    kept(activity);
                }
            }, 90_000);
            return;
        }
        check(activity, "unasked", new Check() {
            @Override public String run() {
                if (held(activity, NAMES[0]) || held(activity, NAMES[1])) {
                    return "held before the request";
                }
                if (activity.shouldShowRequestPermissionRationale(NAMES[0])) {
                    return "a reason to explain before the request";
                }
                try (Cursor c = activity.getContentResolver().query(CALENDARS, null, null, null, null)) {
                    return "the calendars without the permission: " + c;
                } catch (SecurityException expected) {
                    return String.valueOf(expected.getMessage()).contains(NAMES[0]) ? null : expected.toString();
                }
            }
        });
        activity.requestPermissions(new String[] {NAMES[1], NAMES[0], Manifest.permission.READ_CONTACTS}, REQUEST);
    }

    static void result(final Activity activity, final String[] names, final int[] results) {
        check(activity, "granted", new Check() {
            @Override public String run() throws Exception {
                if (!Arrays.equals(results, new int[] {PackageManager.PERMISSION_GRANTED, PackageManager.PERMISSION_GRANTED, PackageManager.PERMISSION_DENIED})) {
                    return Arrays.toString(names) + Arrays.toString(results);
                }
                if (!held(activity, NAMES[0]) || !held(activity, NAMES[1]) || activity.shouldShowRequestPermissionRationale(NAMES[0])) {
                    return "the answer and the state differ";
                }
                return DeviceAnswers.permissions(activity);
            }
        });
        new Thread("calendar app") {
            @Override public void run() {
                all(activity);
                AppsActivity.record(activity, "cal_end", "1");
            }
        }.start();
    }

    private static Uri synced(Uri uri) {
        return uri.buildUpon().appendQueryParameter(CalendarContract.CALLER_IS_SYNCADAPTER, "true").appendQueryParameter(CalendarContract.Calendars.ACCOUNT_NAME, ACCOUNT)
                .appendQueryParameter(CalendarContract.Calendars.ACCOUNT_TYPE, CalendarContract.ACCOUNT_TYPE_LOCAL).build();
    }

    /** The rows, each its columns with a space between them. */
    private static List<String> rows(Context context, Uri uri, String[] columns, String selection, String[] args, String order) {
        List<String> rows = new ArrayList<>();
        try (Cursor c = context.getContentResolver().query(uri, columns, selection, args, order)) {
            while (c.moveToNext()) {
                StringBuilder row = new StringBuilder();
                for (int i = 0; i < columns.length; i++) {
                    row.append(i == 0 ? "" : " ").append(c.getString(i));
                }
                rows.add(row.toString());
            }
        }
        return rows;
    }

    private static String same(Object got, Object wanted) {
        return wanted.equals(got) ? null : got + " and not " + wanted;
    }

    private static ContentValues event(String title, long begin, String zone) {
        ContentValues values = new ContentValues();
        values.put(Events.CALENDAR_ID, calendar);
        values.put(Events.TITLE, title);
        values.put(Events.DTSTART, begin);
        values.put(Events.EVENT_TIMEZONE, zone);
        return values;
    }

    private static long newYork(int month, int day, int hour) {
        return ZonedDateTime.of(2027, month, day, hour, 0, 0, 0, ZoneId.of(ZONE)).toInstant().toEpochMilli();
    }

    private static Uri between(Uri uri, long from, long to) {
        Uri.Builder builder = uri.buildUpon();
        ContentUris.appendId(builder, from);
        ContentUris.appendId(builder, to);
        return builder.build();
    }

    /** An event with a reminder ten minutes before it, which is due at the time given. */
    private static long reminded(Context context, String title, long due) {
        ContentResolver resolver = context.getContentResolver();
        ContentValues values = event(title, due + 10 * MINUTE, "Asia/Jerusalem");
        values.put(Events.DTEND, due + 2 * HOUR);
        long id = ContentUris.parseId(resolver.insert(Events.CONTENT_URI, values));
        ContentValues reminder = new ContentValues();
        reminder.put(Reminders.EVENT_ID, id);
        reminder.put(Reminders.MINUTES, 10);
        reminder.put(Reminders.METHOD, Reminders.METHOD_ALERT);
        resolver.insert(Reminders.CONTENT_URI, reminder);
        return id;
    }

    private static void all(final Context context) {
        final ContentResolver resolver = context.getContentResolver();
        check(context, "empty", new Check() {
            @Override public String run() {
                return same(rows(context, CALENDARS, new String[] {"_id"}, null, null, null).size(), 0);
            }
        });
        check(context, "local", new Check() {
            @Override public String run() {
                ContentValues[] colors = new ContentValues[2];
                for (int i = 0; i < 2; i++) {
                    colors[i] = new ContentValues();
                    colors[i].put(Colors.COLOR, i == 0 ? 0xff3366cc : 0xffcc6633);
                    colors[i].put(Colors.COLOR_KEY, String.valueOf(i + 1));
                    colors[i].put(Colors.COLOR_TYPE, i == 0 ? Colors.TYPE_CALENDAR : Colors.TYPE_EVENT);
                }
                resolver.bulkInsert(synced(Colors.CONTENT_URI), colors);
                ContentValues values = new ContentValues();
                values.put(CalendarContract.Calendars.ACCOUNT_NAME, ACCOUNT);
                values.put(CalendarContract.Calendars.ACCOUNT_TYPE, CalendarContract.ACCOUNT_TYPE_LOCAL);
                values.put(CalendarContract.Calendars.NAME, "own");
                values.put(CalendarContract.Calendars.CALENDAR_DISPLAY_NAME, "MARK calendar");
                values.put(CalendarContract.Calendars.CALENDAR_COLOR_KEY, "1");
                values.put(CalendarContract.Calendars.CALENDAR_ACCESS_LEVEL, CalendarContract.Calendars.CAL_ACCESS_OWNER);
                values.put(CalendarContract.Calendars.OWNER_ACCOUNT, ACCOUNT);
                values.put(CalendarContract.Calendars.VISIBLE, 1);
                values.put(CalendarContract.Calendars.SYNC_EVENTS, 1);
                values.put(CalendarContract.Calendars.CALENDAR_TIME_ZONE, ZONE);
                try {  // only as the account's own adapter
                    return "a calendar of no adapter: " + resolver.insert(CALENDARS, values);
                } catch (IllegalArgumentException expected) {
                    calendar = ContentUris.parseId(resolver.insert(synced(CALENDARS), values));
                }
                return same(rows(context, CALENDARS, new String[] {"_id", "calendar_color", "account_type", "isPrimary"}, "calendar_access_level>=500 AND visible=1", null, null),
                        Arrays.asList(calendar + " " + 0xff3366cc + " LOCAL 1"));
            }
        });
        check(context, "event", new Check() {
            @Override public String run() throws Exception {
                // As an editor saves a new event: all of it in one batch, by back reference.
                ContentValues values = event("MARK once שלום", newYork(3, 10, 9), ZONE);
                values.put(Events.DTEND, newYork(3, 10, 10));
                values.put(Events.EVENT_COLOR_KEY, "2");
                values.put(Events.EVENT_LOCATION, "MARK place");
                ArrayList<ContentProviderOperation> batch = new ArrayList<>();
                batch.add(ContentProviderOperation.newInsert(Events.CONTENT_URI).withValues(values).build());
                batch.add(ContentProviderOperation.newInsert(Reminders.CONTENT_URI).withValueBackReference(Reminders.EVENT_ID, 0)
                        .withValue(Reminders.MINUTES, 10).withValue(Reminders.METHOD, Reminders.METHOD_ALERT).build());
                batch.add(ContentProviderOperation.newInsert(Attendees.CONTENT_URI).withValueBackReference(Attendees.EVENT_ID, 0)
                        .withValue(Attendees.ATTENDEE_EMAIL, "someone@example.com").withValue(Attendees.ATTENDEE_NAME, "MARK guest")
                        .withValue(Attendees.ATTENDEE_RELATIONSHIP, Attendees.RELATIONSHIP_ATTENDEE).withValue(Attendees.ATTENDEE_TYPE, Attendees.TYPE_REQUIRED)
                        .withValue(Attendees.ATTENDEE_STATUS, Attendees.ATTENDEE_STATUS_INVITED).build());
                batch.add(ContentProviderOperation.newInsert(synced(ExtendedProperties.CONTENT_URI)).withValueBackReference(ExtendedProperties.EVENT_ID, 0)
                        .withValue(ExtendedProperties.NAME, "MARK name").withValue(ExtendedProperties.VALUE, "MARK value").build());
                ContentProviderResult[] done = resolver.applyBatch(CalendarContract.AUTHORITY, batch);
                single = ContentUris.parseId(done[0].uri);
                Uri uri = ContentUris.withAppendedId(Events.CONTENT_URI, single);
                ContentValues change = new ContentValues();
                change.put(Events.TITLE, "MARK moved שלום");
                change.put(Events.DTSTART, newYork(3, 10, 12));
                change.put(Events.DTEND, newYork(3, 10, 13));
                int changed = resolver.update(uri, change, null, null);
                String own = "event_id=" + single;
                List<String> got = rows(context, uri, new String[] {"title", "dtstart", "hasAlarm", "hasAttendeeData", "eventColor", "account_type"}, null, null, null);
                got.addAll(rows(context, Reminders.CONTENT_URI, new String[] {"minutes", "method"}, own, null, null));
                got.addAll(rows(context, Attendees.CONTENT_URI, new String[] {"attendeeEmail"}, own, null, null));
                got.addAll(rows(context, ExtendedProperties.CONTENT_URI, new String[] {"value"}, own, null, null));
                String wrong = same(got, Arrays.asList("MARK moved שלום " + newYork(3, 10, 12) + " 1 0 " + 0xffcc6633 + " LOCAL", "10 1", "someone@example.com", "MARK value"));
                Uri other = resolver.insert(Events.CONTENT_URI, withEnd(event("MARK other", newYork(3, 10, 15), ZONE)));
                int deleted = resolver.delete(other, null, null);
                return wrong != null ? wrong : changed != 1 || deleted != 1 || !rows(context, other, new String[] {"_id"}, "deleted=0", null, null).isEmpty()
                        ? "changed " + changed + ", deleted " + deleted : null;
            }
        });
        check(context, "weekly", new Check() {
            @Override public String run() {
                // Seven Sundays at nine in New York, over its clock change: one left out, one moved, one cancelled, and a Tuesday added.
                ContentValues values = event("MARK weekly", newYork(3, 7, 9), ZONE);
                values.put(Events.DURATION, "PT1H");
                values.put(Events.RRULE, "FREQ=WEEKLY;COUNT=7;BYDAY=SU");
                values.put(Events.EXDATE, "20270328T130000Z");
                values.put(Events.RDATE, ZONE + ";20270330T090000");
                long weekly = ContentUris.parseId(resolver.insert(Events.CONTENT_URI, values));
                ContentValues moved = new ContentValues();
                moved.put(Events.ORIGINAL_INSTANCE_TIME, newYork(3, 21, 9));
                moved.put(Events.TITLE, "MARK moved one");
                moved.put(Events.DTSTART, newYork(3, 21, 11));
                moved.put(Events.DURATION, "PT2H");
                Uri exceptions = ContentUris.withAppendedId(Events.CONTENT_EXCEPTION_URI, weekly);
                resolver.insert(exceptions, moved);
                ContentValues cancelled = new ContentValues();
                cancelled.put(Events.ORIGINAL_INSTANCE_TIME, newYork(4, 4, 9));
                cancelled.put(Events.STATUS, Events.STATUS_CANCELED);
                resolver.insert(exceptions, cancelled);
                List<String> wanted = new ArrayList<>();
                for (int[] day : new int[][] {{3, 7}, {3, 14}, {3, 21}, {3, 30}, {4, 11}, {4, 18}}) {
                    boolean other = day[1] == 21;
                    long begin = newYork(day[0], day[1], other ? 11 : 9);
                    wanted.add(begin + " " + (begin + (other ? 2 : 1) * HOUR) + (other ? " MARK moved one" : " MARK weekly"));
                }
                // 13:00Z and not 14:00Z after the change: the same time on New York's clocks.
                String clock = same(newYork(3, 14, 9) - newYork(3, 7, 9), 7 * 24 * HOUR - HOUR);
                String got = same(rows(context, between(Instances.CONTENT_URI, newYork(3, 1, 0), newYork(5, 1, 0)), new String[] {"begin", "end", "title"},
                        "(event_id=? OR original_id=?) AND eventStatus IS NOT 2", new String[] {"" + weekly, "" + weekly}, "begin ASC"), wanted);
                if (clock != null || got != null) {
                    return clock != null ? clock : got;
                }
                // An exception as an ordinary event that names the one it belongs to; then the series goes with all of them.
                ContentValues plain = withEnd(event("MARK moved two", newYork(4, 18, 15), ZONE));
                plain.put(Events.ORIGINAL_ID, weekly);
                plain.put(Events.ORIGINAL_INSTANCE_TIME, newYork(4, 18, 9));
                plain.put(Events.ORIGINAL_ALL_DAY, 0);
                resolver.insert(Events.CONTENT_URI, plain);
                Uri last = between(Instances.CONTENT_URI, newYork(4, 18, 0), newYork(4, 19, 0));
                String two = same(rows(context, last, new String[] {"title"}, null, null, null), Arrays.asList("MARK moved two"));
                int deleted = resolver.delete(ContentUris.withAppendedId(Events.CONTENT_URI, weekly), null, null);
                return two != null ? two : same(deleted + " " + rows(context, Events.CONTENT_URI, new String[] {"title"}, null, null, null), "1 [MARK moved שלום]");
            }
        });
        check(context, "days", new Check() {
            @Override public String run() {
                // By days, with an expression for a column, as calendar apps' views ask.
                ContentValues values = event("MARK all day", ZonedDateTime.of(2027, 3, 9, 0, 0, 0, 0, ZoneId.of("UTC")).toInstant().toEpochMilli(), "UTC");
                values.put(Events.ALL_DAY, 1);
                values.put(Events.DTEND, ZonedDateTime.of(2027, 3, 11, 0, 0, 0, 0, ZoneId.of("UTC")).toInstant().toEpochMilli());
                resolver.insert(Events.CONTENT_URI, values);
                ContentValues zone = new ContentValues();
                zone.put(CalendarCache.VALUE, CalendarCache.TIMEZONE_TYPE_HOME);
                resolver.update(CalendarCache.URI, zone, "key=?", new String[] {CalendarCache.KEY_TIMEZONE_TYPE});
                zone.put(CalendarCache.VALUE, ZONE);
                resolver.update(CalendarCache.URI, zone, "key=?", new String[] {CalendarCache.KEY_TIMEZONE_INSTANCES});
                int day = Time.getJulianDay(newYork(3, 9, 12), -5 * 3600);
                String wrong = same(rows(context, between(Instances.CONTENT_BY_DAY_URI, day, day + 1),
                        new String[] {"title", "startDay", "endDay", "allDay=1 OR (end-begin)>=86400000 AS dispAllday"}, "visible=1", null, "startDay,startMinute,title"),
                        Arrays.asList("MARK all day " + day + " " + (day + 1) + " 1", "MARK moved שלום " + (day + 1) + " " + (day + 1) + " 0"));
                return wrong != null ? wrong : same(rows(context, between(EventDays.CONTENT_URI, day, day + 1), new String[] {EventDays.STARTDAY, EventDays.ENDDAY}, "visible=1", null, null),
                        Arrays.asList(day + " " + (day + 1), (day + 1) + " " + (day + 1)));
            }
        });
        check(context, "search", new Check() {
            @Override public String run() {
                Uri range = between(Instances.CONTENT_SEARCH_URI, newYork(3, 1, 0), newYork(5, 1, 0));
                return same(rows(context, range.buildUpon().appendPath("moved שלום").build(), new String[] {"event_id"}, null, null, null), Arrays.asList("" + single));
            }
        });
        check(context, "observer", new Check() {
            @Override public String run() throws Exception {
                final CountDownLatch told = new CountDownLatch(1);
                ContentObserver observer = new ContentObserver(new Handler(Looper.getMainLooper())) {
                    @Override public void onChange(boolean self) {
                        told.countDown();
                    }
                };
                resolver.registerContentObserver(Events.CONTENT_URI, true, observer);
                try {
                    resolver.insert(Events.CONTENT_URI, withEnd(event("MARK seen", newYork(6, 1, 9), ZONE)));
                    return told.await(20, TimeUnit.SECONDS) ? null : "not told";
                } finally {
                    resolver.unregisterContentObserver(observer);
                }
            }
        });
        check(context, "entity", new Check() {
            @Override public String run() {
                return same(rows(context, CalendarEntity.CONTENT_URI, new String[] {"_id"}, null, null, null).size(), 1);
            }
        });
        check(context, "reminder_set", new Check() {
            @Override public String run() {
                long now = System.currentTimeMillis();
                long soon = reminded(context, "MARK soon", now + 20_000);
                reminded(context, "MARK later", now + 75_000);  // due in the run after this one, or missed between them
                for (int i = 0; i < 100; i++) {
                    if (!rows(context, CalendarAlerts.CONTENT_URI, new String[] {"_id"}, "event_id=" + soon + " AND state=" + CalendarAlerts.STATE_SCHEDULED, null, null).isEmpty()) {
                        break;
                    }
                    android.os.SystemClock.sleep(200);
                }
                return same(rows(context, CalendarAlerts.CONTENT_URI, new String[] {"title", "alarmTime", "minutes", "state"}, "event_id=" + soon, null, null),
                        Arrays.asList("MARK soon " + (now + 20_000) + " 10 0"));
            }
        });
    }

    private static ContentValues withEnd(ContentValues values) {
        values.put(Events.DTEND, values.getAsLong(Events.DTSTART) + HOUR);
        return values;
    }

    /** The later run: all of it is still there, and goes with its calendar. */
    private static void kept(final Context context) {
        check(context, "kept", new Check() {
            @Override public String run() {
                List<String> own = rows(context, CALENDARS, new String[] {"_id", "calendar_displayName"}, null, null, null);
                if (own.size() != 1 || !own.get(0).endsWith(" MARK calendar")) {
                    return own.toString();
                }
                int events = rows(context, Events.CONTENT_URI, new String[] {"_id"}, "deleted=0", null, null).size();
                Uri uri = ContentUris.withAppendedId(synced(CALENDARS), Long.parseLong(own.get(0).split(" ")[0]));
                int deleted = context.getContentResolver().delete(uri, null, null);
                int left = rows(context, Events.CONTENT_URI, new String[] {"_id"}, null, null, null).size()
                        + rows(context, Reminders.CONTENT_URI, new String[] {"_id"}, null, null, null).size();
                return same(events + " " + deleted + " " + left, "5 1 0");
            }
        });
        AppsActivity.record(context, "cal_end", "1");
    }

    /** What the calendar tells the app, as its manifest asks. */
    public static final class Told extends BroadcastReceiver {
        @Override
        public void onReceive(final Context context, final Intent intent) {
            if (Intent.ACTION_PROVIDER_CHANGED.equals(intent.getAction())) {
                AppsActivity.record(context, "cal_changed", String.valueOf(intent.getData()));
                return;
            }
            final long time = intent.getLongExtra(CalendarAlerts.ALARM_TIME, -1);
            check(context, "reminded", new Check() {
                @Override public String run() {
                    if (!CalendarContract.ACTION_EVENT_REMINDER.equals(intent.getAction()) || time <= 0
                            || !ContentUris.withAppendedId(CalendarContract.CONTENT_URI, time).equals(intent.getData())) {
                        return intent.toString();
                    }
                    long late = System.currentTimeMillis() - time;
                    List<String> alerts = rows(context, CalendarAlerts.CONTENT_URI, new String[] {"title"}, "state=0 AND alarmTime<=" + time, null, "alarmTime DESC");
                    AppsActivity.record(context, "cal_reminder", (alerts.isEmpty() ? "none" : alerts.get(0)) + " late_ms=" + late);
                    return late >= 0 ? null : "early";
                }
            });
        }
    }
}
