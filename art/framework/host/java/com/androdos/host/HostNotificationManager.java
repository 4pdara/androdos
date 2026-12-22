// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.INotificationManager;
import android.app.NotificationChannel;
import android.app.NotificationChannelGroup;
import android.content.pm.ParceledListSlice;
import android.os.Binder;
import android.os.IBinder;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Host side of {@code INotificationManager} ({@code notification}).
 * AndroDos does not show Android notifications yet (Windows notifications
 * are later work), so notifications are reported disabled for the app and
 * what it posts is recorded and dropped. The app's notification channels and
 * channel groups are kept as NotificationManagerService keeps them (created,
 * listed, looked up and deleted by id), so the lists are never null (the
 * default's null made Conversations' service fail at start); other calls keep
 * the AIDL defaults.
 */
final class HostNotificationManager extends INotificationManager.Default {
    static final String DESCRIPTOR = "android.app.INotificationManager";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostNotificationManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public boolean areNotificationsEnabled(String pkg) {
        HostLog.record("notification.areNotificationsEnabled " + pkg);
        return false;
    }

    @Override
    public boolean areNotificationsEnabledForPackage(String pkg, int uid) {
        return false;
    }

    private static long duration(int duration) {
        return duration == android.widget.Toast.LENGTH_LONG ? 3500 : 2000;
    }

    /** A text toast, shown by the host as SystemUI does (HostToast). */
    @Override
    public boolean enqueueTextToast(String pkg, IBinder token, CharSequence text, int duration, boolean isUiContext,
            int displayId, final android.app.ITransientNotificationCallback callback) {
        HostLog.record("notification.enqueueTextToast");
        if (!HostActivityLauncher.interactive()) {
            return true;
        }
        HostToast.show(token, text, duration(duration), callback == null ? null : new Runnable() {
            @Override public void run() {
                try {
                    callback.onToastShown();
                } catch (android.os.RemoteException e) {
                    HostLog.record("toast.callback " + e);
                }
            }
        }, callback == null ? null : new Runnable() {
            @Override public void run() {
                try {
                    callback.onToastHidden();
                } catch (android.os.RemoteException e) {
                    HostLog.record("toast.callback " + e);
                }
            }
        });
        return true;
    }

    /** A toast with the app's own view: the app shows it itself, over the activity in front, for as long as it is told. */
    @Override
    public boolean enqueueToast(String pkg, IBinder token, final android.app.ITransientNotification callback, final int duration,
            boolean isUiContext, int displayId) {
        HostLog.record("notification.enqueueToast");
        if (!HostActivityLauncher.interactive() || callback == null) {
            return true;
        }
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                android.app.Activity activity = HostTask.front();
                if (activity == null) {
                    return;
                }
                try {
                    callback.show(activity.getActivityToken());
                } catch (android.os.RemoteException e) {
                    HostLog.record("toast.callback " + e);
                    return;
                }
                activity.getWindow().getDecorView().postDelayed(new Runnable() {
                    @Override public void run() {
                        try {
                            callback.hide();
                        } catch (android.os.RemoteException e) {
                            HostLog.record("toast.callback " + e);
                        }
                    }
                }, duration(duration));
            }
        });
        return true;
    }

    @Override
    public void cancelToast(String pkg, IBinder token) {
        HostToast.cancel(token);
    }

    private final Map<String, NotificationChannel> channels = new LinkedHashMap<>();
    private final Map<String, NotificationChannelGroup> groups = new LinkedHashMap<>();

    @Override
    @SuppressWarnings("unchecked")
    public synchronized void createNotificationChannels(String pkg, ParceledListSlice list) {
        for (NotificationChannel channel : (List<NotificationChannel>) list.getList()) {
            if (channel == null || channel.getId() == null) {
                throw new IllegalArgumentException("Channel id required");
            }
            NotificationChannel existing = channels.get(channel.getId());
            if (existing != null) {
                // As on Android: an existing channel keeps its settings; name and description follow the app.
                existing.setName(channel.getName());
                existing.setDescription(channel.getDescription());
            } else {
                channels.put(channel.getId(), channel);
            }
        }
        HostLog.record("notification.createNotificationChannels " + channels.size());
    }

    @Override
    @SuppressWarnings("unchecked")
    public synchronized void createNotificationChannelGroups(String pkg, ParceledListSlice list) {
        for (NotificationChannelGroup group : (List<NotificationChannelGroup>) list.getList()) {
            groups.put(group.getId(), group);
        }
    }

    @Override
    public synchronized NotificationChannel getNotificationChannel(String callingPkg, int userId, String pkg, String channelId) {
        return channelId == null ? null : channels.get(channelId);
    }

    @Override
    public synchronized ParceledListSlice getNotificationChannels(String callingPkg, String targetPkg, int userId) {
        return new ParceledListSlice<>(new ArrayList<>(channels.values()));
    }

    @Override
    public synchronized void deleteNotificationChannel(String pkg, String channelId) {
        channels.remove(channelId);
    }

    @Override
    public synchronized ParceledListSlice getNotificationChannelGroups(String pkg) {
        return new ParceledListSlice<>(new ArrayList<>(groups.values()));
    }

    @Override
    public synchronized void deleteNotificationChannelGroup(String pkg, String groupId) {
        groups.remove(groupId);
    }
}
