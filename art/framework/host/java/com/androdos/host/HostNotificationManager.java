// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.INotificationManager;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationChannelGroup;
import android.app.NotificationManager;
import android.content.pm.ParceledListSlice;
import android.os.Binder;
import android.os.Build;
import android.os.IBinder;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Host side of {@code INotificationManager} ({@code notification}).
 * What the app posts is shown as Windows notifications ({@link
 * HostNotifications}); whether it may is the user's decision, and the app is
 * told so. As on Android, a notification without its channel, or in a channel
 * without importance, is not posted. The app's notification channels and
 * channel groups are kept as NotificationManagerService keeps them (created,
 * listed, looked up and deleted by id), so the lists are never null (the
 * default's null made Conversations' service fail at start); other calls keep
 * the AIDL defaults.
 */
final class HostNotificationManager extends INotificationManager.Default {
    static final String DESCRIPTOR = "android.app.INotificationManager";
    private static HostNotificationManager installed;
    private final Binder binder = new Binder(DESCRIPTOR);

    HostNotificationManager() {
        binder.attachInterface(this, DESCRIPTOR);
        installed = this;
    }

    static HostNotificationManager get() {
        return installed;
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public boolean areNotificationsEnabled(String pkg) {
        boolean enabled = HostNotifications.enabled();
        HostLog.record("notification.areNotificationsEnabled " + pkg + " " + enabled);
        return enabled;
    }

    @Override
    public boolean areNotificationsEnabledForPackage(String pkg, int uid) {
        return HostPermissions.ownUid(uid) && HostNotifications.enabled();
    }

    @Override
    public int getPackageImportance(String pkg) {
        return HostNotifications.enabled() ? NotificationManager.IMPORTANCE_DEFAULT : NotificationManager.IMPORTANCE_NONE;
    }

    @Override
    public boolean canNotifyAsPackage(String callingPkg, String targetPkg, int userId) {
        return callingPkg != null && callingPkg.equals(targetPkg);
    }

    /** The permission that lets a notification open a screen of its own (a normal one, for calls and alarms). */
    private static final String FULL_SCREEN = "android.permission.USE_FULL_SCREEN_INTENT";

    /** {@link HostNotifications} opens it where the app is on the screen, else when its user comes back to it. */
    @Override
    public boolean canUseFullScreenIntent(android.content.AttributionSource source) {
        return HostPermissions.holds(FULL_SCREEN, android.os.Process.myUid());
    }

    // ---- Posting.

    @Override
    public void enqueueNotificationWithTag(String pkg, String opPkg, String tag, int id, Notification notification, int userId) {
        post(pkg, opPkg, tag, id, notification, false);
    }

    /** The notification of a service that runs in the foreground (IActivityManager.setServiceForeground). */
    void postForeground(int id, Notification notification) {
        String own = HostActivityLauncher.packageName();
        post(own, own, null, id, notification, true);
    }

    private void post(String pkg, String opPkg, String tag, int id, Notification notification, boolean service) {
        if (pkg == null || notification == null) {
            throw new IllegalArgumentException("null not allowed: pkg=" + pkg + " id=" + id + " notification=" + notification);
        }
        int importance;
        android.net.Uri sound;
        android.media.AudioAttributes attributes;
        boolean badge = true;  // the dot on the app's icon
        int target = HostActivityLauncher.applicationInfo().targetSdkVersion;
        if (target >= Build.VERSION_CODES.O) {
            NotificationChannel channel;
            synchronized (this) {
                channel = notification.getChannelId() == null ? null : channels.get(notification.getChannelId());
            }
            if (channel == null) {
                HostLog.record("notification.noChannel");
                return;
            }
            importance = channel.getImportance();
            sound = channel.getSound();
            attributes = channel.getAudioAttributes();
            badge = channel.canShowBadge();
        } else {
            // Before channels: the notification's own priority and sound.
            importance = notification.priority >= Notification.PRIORITY_HIGH ? NotificationManager.IMPORTANCE_HIGH
                    : notification.priority == Notification.PRIORITY_DEFAULT ? NotificationManager.IMPORTANCE_DEFAULT
                    : notification.priority == Notification.PRIORITY_LOW ? NotificationManager.IMPORTANCE_LOW : NotificationManager.IMPORTANCE_MIN;
            sound = (notification.defaults & Notification.DEFAULT_SOUND) != 0
                    ? android.provider.Settings.System.DEFAULT_NOTIFICATION_URI : notification.sound;
            attributes = notification.audioAttributes;
        }
        if (importance == NotificationManager.IMPORTANCE_NONE) {
            HostLog.record("notification.channelBlocked");
            return;
        }
        boolean opens = notification.fullScreenIntent != null && importance >= NotificationManager.IMPORTANCE_HIGH
                && (target < Build.VERSION_CODES.Q || HostPermissions.holds(FULL_SCREEN, android.os.Process.myUid()));
        HostNotifications.post(pkg, opPkg, tag, id, notification, importance, sound, attributes, opens, service, badge);
    }

    @Override
    public void cancelNotificationWithTag(String pkg, String opPkg, String tag, int id, int userId) {
        HostNotifications.cancel(tag, id, false);
    }

    @Override
    public void cancelAllNotifications(String pkg, int userId) {
        HostNotifications.cancelAll();
    }

    @Override
    @SuppressWarnings({"unchecked", "rawtypes"})
    public ParceledListSlice getAppActiveNotifications(String callingPkg, int userId) {
        return new ParceledListSlice(HostNotifications.active());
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
                android.net.Uri[] chosen = HostSounds.ofChannel(channel.getId());
                if (chosen != null) {
                    channel.setSound(chosen[0], channel.getAudioAttributes());
                }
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

    /** The user chose the sound of a channel ({@link HostSoundPicker}); it holds in later runs too. */
    synchronized void chooseSound(String channelId, android.net.Uri sound) {
        NotificationChannel channel = channels.get(channelId);
        HostSounds.chooseForChannel(channelId, sound);
        if (channel != null) {
            channel.setSound(sound, channel.getAudioAttributes() != null ? channel.getAudioAttributes() : Notification.AUDIO_ATTRIBUTES_DEFAULT);
        }
    }

    @Override
    public synchronized ParceledListSlice getNotificationChannels(String callingPkg, String targetPkg, int userId) {
        return new ParceledListSlice<>(new ArrayList<>(channels.values()));
    }

    @Override
    public synchronized void deleteNotificationChannel(String pkg, String channelId) {
        channels.remove(channelId);
        HostNotifications.cancelChannel(channelId);
    }

    @Override
    public synchronized ParceledListSlice getNotificationChannelGroups(String pkg) {
        return new ParceledListSlice<>(new ArrayList<>(groups.values()));
    }

    @Override
    public synchronized void deleteNotificationChannelGroup(String pkg, String groupId) {
        groups.remove(groupId);
    }

    /** Do not disturb is off; this is the platform's default policy for it (calls and messages of anyone). */
    @Override
    public android.app.NotificationManager.Policy getNotificationPolicy(String pkg) {
        return new android.app.NotificationManager.Policy(android.app.NotificationManager.Policy.PRIORITY_CATEGORY_CALLS
                | android.app.NotificationManager.Policy.PRIORITY_CATEGORY_MESSAGES | android.app.NotificationManager.Policy.PRIORITY_CATEGORY_ALARMS
                | android.app.NotificationManager.Policy.PRIORITY_CATEGORY_MEDIA, android.app.NotificationManager.Policy.PRIORITY_SENDERS_ANY,
                android.app.NotificationManager.Policy.PRIORITY_SENDERS_ANY);
    }

    @Override
    public android.app.NotificationManager.Policy getConsolidatedNotificationPolicy() {
        return getNotificationPolicy(null);
    }

    @Override
    public java.util.List<String> getEnabledNotificationListenerPackages() {
        return new java.util.ArrayList<>();
    }
}
