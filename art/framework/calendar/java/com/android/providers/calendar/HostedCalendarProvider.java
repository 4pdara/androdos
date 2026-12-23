// SPDX-License-Identifier: Apache-2.0
package com.android.providers.calendar;

import android.Manifest;
import android.app.AlarmManager;
import android.app.PendingIntent;
import android.content.AttributionSource;
import android.content.ComponentName;
import android.content.ContentResolver;
import android.content.ContentUris;
import android.content.ContentValues;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.IContentProvider;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.database.Cursor;
import android.net.Uri;
import android.os.Binder;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.StrictMode;
import android.os.SystemClock;
import android.provider.CalendarContract;
import android.provider.CalendarContract.CalendarAlerts;
import android.text.format.DateUtils;
import android.util.Log;

import java.io.File;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.Map;
import java.util.Set;

/**
 * The original calendar provider inside the process of the one app it serves
 * (art/framework/CALENDAR-HOST.md). A device has it in a process of its own,
 * with receivers and a job for its alarms; here:
 *
 * <ul>
 * <li>its database is in the directory the host gives, inside the app's data;
 * <li>it checks the app's permissions itself, since the original takes a
 *     caller of its own UID for itself;
 * <li>its alarms wait in the alarm manager as listeners, and what is due runs
 *     on its own thread; the broadcasts go to the app alone;
 * <li>the start of the process is its boot: alarms are not kept, so they are
 *     made again from the reminders;
 * <li>a calendar stays until the app deletes it, whatever its account;
 * <li>a single occurrence of a repeating event can be changed and deleted in a
 *     calendar without an account too.
 * </ul>
 */
public final class HostedCalendarProvider extends CalendarProvider2 {
    /** Marks the provider's own use of itself; an app's context has the tags of its manifest. */
    private static final String OWN = "androdos.calendar.provider";
    private static final String CHECK_PREFERENCES = "sanity.xml";  // CalendarConfidenceChecker's
    private static final String LOCAL = "(SELECT _id FROM Calendars WHERE account_type='" + CalendarContract.ACCOUNT_TYPE_LOCAL + "')";
    private final File directory;
    private final String app;
    private volatile boolean reads;
    private volatile boolean writes;

    public HostedCalendarProvider(File directory, String app) {
        this.directory = directory;
        this.app = app;
    }

    @Override
    public void attachInfo(Context context, ProviderInfo info) {
        // When the last check was, of another run: not a check that is late now.
        new File(directory, CHECK_PREFERENCES).delete();
        super.attachInfo(new OwnContext(context), info);
    }

    /**
     * What the original does on a thread after its start, and what its receiver
     * does after a boot. Without its look at the accounts: a device removes the
     * calendars of an account that is gone, since a server has them. Nothing is
     * synchronized here, so what is in this file is the only copy, and stays.
     */
    @Override
    protected void postInitialize() {
        ((Alarms) mCalendarAlarm).start();
    }

    // The permissions.

    @Override
    protected int enforceReadPermissionInner(Uri uri, AttributionSource source) {
        if (!reads) {
            enforce(uri, source, Manifest.permission.READ_CALENDAR, "reading");
            reads = !OWN.equals(source.getAttributionTag());  // a permission is not taken back while the app runs
        }
        return PackageManager.PERMISSION_GRANTED;
    }

    @Override
    protected int enforceWritePermissionInner(Uri uri, AttributionSource source) {
        if (!writes) {
            enforce(uri, source, Manifest.permission.WRITE_CALENDAR, "writing");
            writes = !OWN.equals(source.getAttributionTag());
        }
        return PackageManager.PERMISSION_GRANTED;
    }

    private void enforce(Uri uri, AttributionSource source, String permission, String what) {
        int pid = Binder.getCallingPid();
        int uid = Binder.getCallingUid();
        if (!OWN.equals(source.getAttributionTag())
                && getContext().checkPermission(permission, pid, uid) != PackageManager.PERMISSION_GRANTED) {
            throw new SecurityException("Permission Denial: " + what + " " + CalendarProvider2.class.getName() + " uri " + uri
                    + " from pid=" + pid + ", uid=" + uid + " requires " + permission + ", or grantUriPermission()");
        }
    }

    // One occurrence of a repeating event.

    /**
     * The original takes the occurrence that an exception replaces or cancels
     * out of the instances by the repeating event's {@code _sync_id}, which only
     * a server's adapter gives. So on a device "only this event" leaves the old
     * occurrence of a calendar without an account in place. Here such an event
     * has an id from the start, as if it were synchronized.
     */
    @Override
    protected Uri insertInTransaction(Uri uri, ContentValues values, boolean callerIsSyncAdapter) {
        Uri made = super.insertInTransaction(uri, values, callerIsSyncAdapter);
        if (made != null && ofEvents(uri)) {
            mDb.execSQL("UPDATE Events SET _sync_id='androdos-'||_id WHERE _id=? AND _sync_id IS NULL AND calendar_id IN " + LOCAL,
                    new Object[] {ContentUris.parseId(made)});
        }
        return made;
    }

    /**
     * An event with an id is only marked as deleted, for its adapter to tell the
     * server and remove it, and its exceptions wait for the same. Nothing would
     * remove them here: they go at once, as those without an id do.
     */
    @Override
    protected int deleteInTransaction(Uri uri, String selection, String[] selectionArgs, boolean callerIsSyncAdapter) {
        int count = super.deleteInTransaction(uri, selection, selectionArgs, callerIsSyncAdapter);
        if (count > 0 && ofEvents(uri)) {
            mDb.execSQL("DELETE FROM Events WHERE deleted=1 AND calendar_id IN " + LOCAL);
            mDb.execSQL("DELETE FROM Events WHERE original_id IS NOT NULL AND original_id NOT IN (SELECT _id FROM Events) AND calendar_id IN " + LOCAL);
        }
        return count;
    }

    private static boolean ofEvents(Uri uri) {
        String table = uri.getPathSegments().isEmpty() ? "" : uri.getPathSegments().get(0);
        return "events".equals(table) || "exception".equals(table);
    }

    /** Who changed an event (Events.MUTATORS): the app is the only caller. */
    @Override
    protected String getCallingPackageName() {
        return app;
    }

    @Override
    protected void initCalendarAlarm() {
        mCalendarAlarm = new Alarms(getContext());
    }

    /** When reminders are due: the original's search and table, with this process's own way to wait and tell. */
    private final class Alarms extends CalendarAlarmManager {
        private static final long CHECK_INTERVAL = 6 * DateUtils.HOUR_IN_MILLIS;  // CalendarReceiver's
        private final AlarmManager manager;
        private final Handler handler;
        private final Map<Long, AlarmManager.OnAlarmListener> waiting = new HashMap<>();
        private boolean remove;

        private final Runnable check = new Runnable() {
            @Override public void run() {
                boolean removeAlarms;
                synchronized (waiting) {
                    removeAlarms = remove;
                    remove = false;
                }
                try {
                    runScheduleNextAlarm(removeAlarms, HostedCalendarProvider.this);
                } catch (RuntimeException e) {
                    Log.e(TAG, "The next reminder could not be looked up: " + e.getClass().getName());
                }
                manager.setExact(AlarmManager.ELAPSED_REALTIME_WAKEUP, SystemClock.elapsedRealtime() + CHECK_INTERVAL, TAG, later, handler);
            }
        };
        private final AlarmManager.OnAlarmListener later = new AlarmManager.OnAlarmListener() {
            @Override public void onAlarm() {
                check.run();
            }
        };
        private final Runnable changed = new Runnable() {
            @Override public void run() {
                getContext().sendBroadcast(new Intent(Intent.ACTION_PROVIDER_CHANGED, CalendarContract.CONTENT_URI)
                        .addFlags(Intent.FLAG_RECEIVER_REPLACE_PENDING | Intent.FLAG_RECEIVER_INCLUDE_BACKGROUND));
            }
        };

        Alarms(Context context) {
            super(context);
            manager = context.getSystemService(AlarmManager.class);
            HandlerThread thread = new HandlerThread("CalendarProvider", android.os.Process.THREAD_PRIORITY_BACKGROUND);
            thread.setDaemon(true);
            thread.start();
            handler = new Handler(thread.getLooper());
        }

        @Override
        void checkNextAlarm(boolean removeAlarms) {
            if (!mNextAlarmCheckScheduled.getAndSet(true) || removeAlarms) {
                synchronized (waiting) {
                    remove |= removeAlarms;
                }
                handler.removeCallbacks(check);
                handler.postDelayed(check, ALARM_CHECK_DELAY_MILLIS);
            }
        }

        void start() {
            handler.post(new Runnable() {
                @Override public void run() {
                    try {
                        doUpdateTimezoneDependentFields();
                    } catch (RuntimeException e) {
                        Log.e(TAG, "The time zone could not be looked at: " + e.getClass().getName());
                    }
                }
            });
            checkNextAlarm(true);
        }

        void checkNow() {
            handler.post(check);
        }

        /** The reminder's broadcast at its time, then the search for the next one (CalendarProviderBroadcastReceiver). */
        @Override
        public void scheduleAlarm(final long alarmTime) {
            AlarmManager.OnAlarmListener due = new AlarmManager.OnAlarmListener() {
                @Override public void onAlarm() {
                    synchronized (waiting) {
                        waiting.remove(alarmTime);
                    }
                    getContext().sendBroadcast(new Intent(CalendarContract.ACTION_EVENT_REMINDER)
                            .setData(ContentUris.withAppendedId(CalendarContract.CONTENT_URI, alarmTime))
                            .putExtra(CalendarAlerts.ALARM_TIME, alarmTime).setFlags(Intent.FLAG_RECEIVER_INCLUDE_BACKGROUND));
                    check.run();
                }
            };
            synchronized (waiting) {
                AlarmManager.OnAlarmListener before = waiting.put(alarmTime, due);
                if (before != null) {
                    manager.cancel(before);
                }
            }
            manager.setExact(AlarmManager.RTC_WAKEUP, alarmTime, TAG, due, handler);
        }

        /** CalendarContract's own search, whose alarms would be pending intents without a package. */
        @Override
        public void rescheduleMissedAlarms(ContentResolver resolver) {
            long now = System.currentTimeMillis();
            Set<Long> times = new LinkedHashSet<>();
            try (Cursor missed = resolver.query(CalendarAlerts.CONTENT_URI, new String[] {CalendarAlerts.ALARM_TIME},
                    CalendarAlerts.STATE + "=" + CalendarAlerts.STATE_SCHEDULED + " AND " + CalendarAlerts.ALARM_TIME + "<? AND "
                            + CalendarAlerts.ALARM_TIME + ">? AND " + CalendarAlerts.END + ">=?",
                    new String[] {Long.toString(now), Long.toString(now - DateUtils.DAY_IN_MILLIS), Long.toString(now)},
                    CalendarAlerts.ALARM_TIME + " ASC")) {
                while (missed != null && missed.moveToNext()) {
                    times.add(missed.getLong(0));
                }
            }
            for (long time : times) {
                scheduleAlarm(time);
            }
        }

        /** Only the provider's word that something changed waits here; a later change starts the wait again. */
        @Override
        public void setAndAllowWhileIdle(int type, long triggerAtTime, PendingIntent operation) {
            operation.cancel();
            handler.removeCallbacks(changed);
            handler.postDelayed(changed, Math.max(0, triggerAtTime - SystemClock.elapsedRealtime()));
        }
    }

    /** The host's context with this provider's files, itself as its provider, and the app as the only receiver. */
    private final class OwnContext extends ContextWrapper {
        private final AttributionSource source;
        private ContentResolver resolver;

        OwnContext(Context base) {
            super(base);
            source = new AttributionSource.Builder(android.os.Process.myUid()).setPid(android.os.Process.myPid())
                    .setPackageName(app).setAttributionTag(OWN).build();
        }

        @Override
        public Context getApplicationContext() {
            return this;
        }

        @Override
        public AttributionSource getAttributionSource() {
            return source;
        }

        @Override
        public File getDatabasePath(String name) {
            return new File(directory, name);
        }

        @Override
        public SharedPreferences getSharedPreferences(String name, int mode) {
            return super.getSharedPreferences(new File(directory, name + ".xml"), mode);
        }

        @Override
        public synchronized ContentResolver getContentResolver() {
            if (resolver == null) {
                resolver = new OwnResolver(this, super.getContentResolver());
            }
            return resolver;
        }

        @Override
        public void sendBroadcast(Intent intent) {
            ComponentName to = intent.getComponent();
            if (to != null && CalendarProviderBroadcastReceiver.class.getName().equals(to.getClassName())) {
                ((Alarms) mCalendarAlarm).checkNow();  // CalendarAlarmManager.checkNextAlarmCheckRightNow
                return;
            }
            // The address names no file and no secret: an app's own strict mode is not about it (CalendarAlerts.scheduleAlarm).
            StrictMode.VmPolicy policy = StrictMode.allowVmViolations();
            try {
                super.sendBroadcast(intent.setPackage(app));
            } finally {
                StrictMode.setVmPolicy(policy);
            }
        }
    }

    private final class OwnResolver extends ContentResolver {
        private final ContentResolver others;

        OwnResolver(Context context, ContentResolver others) {
            super(context);
            this.others = others;
        }

        private boolean own(IContentProvider provider) {
            return provider == getIContentProvider();
        }

        @Override
        protected IContentProvider acquireProvider(Context context, String name) {
            return CalendarContract.AUTHORITY.equals(name) ? getIContentProvider() : others.acquireProvider(name);
        }

        @Override
        protected IContentProvider acquireExistingProvider(Context context, String name) {
            return acquireProvider(context, name);
        }

        @Override
        protected IContentProvider acquireUnstableProvider(Context context, String name) {
            return acquireProvider(context, name);
        }

        @Override
        public boolean releaseProvider(IContentProvider provider) {
            return own(provider) || others.releaseProvider(provider);
        }

        @Override
        public boolean releaseUnstableProvider(IContentProvider provider) {
            return releaseProvider(provider);
        }

        @Override
        public void unstableProviderDied(IContentProvider provider) {
            // Every provider was acquired as a stable one.
        }
    }
}
