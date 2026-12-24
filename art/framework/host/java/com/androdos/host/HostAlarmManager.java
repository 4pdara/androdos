// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.AlarmManager;
import android.app.IAlarmCompleteListener;
import android.app.IAlarmListener;
import android.app.IAlarmManager;
import android.app.PendingIntent;
import android.os.Binder;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.RemoteException;
import android.os.SystemClock;
import android.os.WorkSource;

import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code IAlarmManager} ({@code alarm}). Alarms are kept while
 * the app's process runs: while its window is open, and after that when its
 * user keeps it in the background ({@link HostBackground}); as after a force
 * stop, the app sets them again on its next start. Every alarm is delivered exactly at its time on the
 * main thread: through its listener ({@code OnAlarmListener}) or by sending
 * its pending intent ({@link HostBroadcasts}); repeating alarms repeat at
 * their interval. Setting an alarm for the same pending intent or listener
 * replaces it, as on Android.
 *
 * <p>A wait in Windows does not go on while the PC sleeps and knows nothing of
 * a clock that is set, so no wait is longer than {@link #LOOK_AGAIN}: an alarm
 * whose time passed meanwhile comes within that time.
 */
final class HostAlarmManager extends IAlarmManager.Default {
    static final String DESCRIPTOR = "android.app.IAlarmManager";
    private static final long LOOK_AGAIN = 20_000;
    private final Binder binder = new Binder(DESCRIPTOR);
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Object lock = new Object();
    private final List<Alarm> alarms = new ArrayList<>();

    private final class Alarm implements Runnable {
        final PendingIntent operation;
        final IAlarmListener listener;
        final long interval;
        final AlarmManager.AlarmClockInfo clock;
        final int type;
        /** In the clock of its type. */
        long trigger;

        Alarm(int type, long trigger, PendingIntent operation, IAlarmListener listener, long interval, AlarmManager.AlarmClockInfo clock) {
            this.type = type;
            this.trigger = trigger;
            this.operation = operation;
            this.listener = listener;
            this.interval = interval;
            this.clock = clock;
        }

        boolean same(PendingIntent operation, IAlarmListener listener) {
            return (operation != null && operation.equals(this.operation))
                    || (listener != null && this.listener != null && listener.asBinder() == this.listener.asBinder());
        }

        /** Under the lock. */
        void await() {
            handler.postDelayed(this, Math.min(delay(type, trigger), LOOK_AGAIN));
        }

        @Override
        public void run() {
            synchronized (lock) {
                if (!alarms.contains(this)) {
                    return;
                }
                if (delay(type, trigger) > 0) {
                    await();
                    return;
                }
                if (interval > 0) {
                    // The next one of its rhythm; those that passed while the PC slept are this one, as on Android.
                    trigger += interval * (1 + (now(type) - trigger) / interval);
                    await();
                } else {
                    alarms.remove(this);
                }
            }
            HostLog.record("alarm.fire " + (operation != null ? operation : "listener"));
            try {
                if (listener != null) {
                    listener.doAlarm(new IAlarmCompleteListener.Stub() {
                        @Override public void alarmComplete(IBinder who) {}
                    });
                } else if (operation != null) {
                    HostBroadcasts.send(operation.getTarget(), 0, null, null, null, null);
                }
            } catch (RemoteException e) {
                HostLog.record("alarm.deliver " + e);
            }
        }
    }

    HostAlarmManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static long now(int type) {
        boolean wall = type == AlarmManager.RTC || type == AlarmManager.RTC_WAKEUP;
        return wall ? System.currentTimeMillis() : SystemClock.elapsedRealtime();
    }

    private static long delay(int type, long triggerAtTime) {
        return Math.max(0, triggerAtTime - now(type));
    }

    @Override
    public void set(String callingPackage, int type, long triggerAtTime, long windowLength, long interval, int flags,
            PendingIntent operation, IAlarmListener listener, String listenerTag, WorkSource workSource,
            AlarmManager.AlarmClockInfo alarmClock) {
        if (operation == null && listener == null) {
            return;
        }
        long wait = delay(type, triggerAtTime);
        Alarm alarm = new Alarm(type, triggerAtTime, operation, listener, Math.max(0, interval), alarmClock);
        synchronized (lock) {
            removeLocked(operation, listener);
            alarms.add(alarm);
            alarm.await();
        }
        HostLog.record("alarm.set type=" + type + " in=" + wait + "ms interval=" + interval);
    }

    private void removeLocked(PendingIntent operation, IAlarmListener listener) {
        for (int i = alarms.size() - 1; i >= 0; i--) {
            Alarm a = alarms.get(i);
            if (a.same(operation, listener)) {
                handler.removeCallbacks(a);
                alarms.remove(i);
            }
        }
    }

    @Override
    public void remove(PendingIntent operation, IAlarmListener listener) {
        synchronized (lock) {
            removeLocked(operation, listener);
        }
        HostLog.record("alarm.remove");
    }

    @Override
    public void removeAll(String packageName) {
        synchronized (lock) {
            for (Alarm a : alarms) {
                handler.removeCallbacks(a);
            }
            alarms.clear();
        }
    }

    @Override
    public long getNextWakeFromIdleTime() {
        return Long.MAX_VALUE;
    }

    @Override
    public AlarmManager.AlarmClockInfo getNextAlarmClock(int userId) {
        AlarmManager.AlarmClockInfo next = null;
        synchronized (lock) {
            for (Alarm a : alarms) {
                if (a.clock != null && (next == null || a.clock.getTriggerTime() < next.getTriggerTime())) {
                    next = a.clock;
                }
            }
        }
        return next;
    }

    /** Every alarm is delivered at its exact time; no policy restricts it. */
    @Override
    public boolean canScheduleExactAlarms(String packageName) {
        return true;
    }

    @Override
    public boolean hasScheduleExactAlarm(String packageName, int userId) {
        return true;
    }
}
