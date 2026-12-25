// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityThread;
import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ParceledListSlice;
import android.media.AudioAttributes;
import android.media.AudioManager;
import android.media.MediaMetadata;
import android.media.Rating;
import android.media.VolumeProvider;
import android.media.session.ISession;
import android.media.session.ISessionCallback;
import android.media.session.ISessionController;
import android.media.session.ISessionControllerCallback;
import android.media.session.ISessionManager;
import android.media.session.MediaController;
import android.media.session.MediaSession;
import android.media.session.ParcelableListBinder;
import android.media.session.PlaybackState;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.RemoteException;
import android.os.ResultReceiver;
import android.view.KeyEvent;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;

/**
 * Host side of {@code ISessionManager} ({@code media_session}), which
 * {@link android.media.session.MediaSession} needs: its constructor asks the
 * service for the session's binder and controller (Auxio's and Transistor's
 * playback services failed at start without it, matrix run 49278704350:
 * MediaSessionManager's service was null). The host is the only process: a
 * session is the app's own, kept here as MediaSessionRecord keeps it (flags,
 * metadata, playback state, extras, rating type, launch intent), and its
 * controller reads them back. No other app or notification shade exists, so no
 * session is ever offered to another controller: the active session list is
 * empty. The buttons of headphones and keyboards, and what Windows shows of
 * the app that plays, are {@link HostMediaControls}. Transport
 * controls a controller sends (play, pause, seek, ...) go to the session's
 * callback, as MediaSessionRecord forwards them.
 */
final class HostMediaSessionService extends ISessionManager.Default {
    static final String DESCRIPTOR = "android.media.session.ISessionManager";
    static final String SERVICE = "media_session";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostMediaSessionService() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public ISession createSession(String packageName, ISessionCallback callback, String tag, Bundle sessionInfo, int userId) {
        if (callback == null) {
            throw new IllegalArgumentException("Controller callback cannot be null");
        }
        return new Session(packageName, callback, tag, sessionInfo);
    }

    @Override
    public List<MediaSession.Token> getSessions(ComponentName listener, int userId) {
        return new ArrayList<>();
    }

    @Override
    public boolean isTrusted(String controllerPackageName, int controllerPid, int controllerUid) {
        // Buttons come from the system, which every session trusts.
        return HostMediaControls.SYSTEM.equals(controllerPackageName) && controllerUid == android.os.Process.SYSTEM_UID;
    }

    /** One session (ISession) and its controller (ISessionController). */
    static final class Session extends ISession.Default {
        private final Binder binder = new Binder("android.media.session.ISession");
        private final Controller controller;
        final String packageName;
        final String tag;
        final Bundle sessionInfo;
        final ISessionCallback callback;
        final List<ISessionControllerCallback> callbacks = new ArrayList<>();
        long flags;
        boolean active;
        boolean destroyed;
        /** HostMediaControls' own, under its lock: it played when it was last asked. */
        boolean played;
        PendingIntent launchIntent;
        MediaMetadata metadata;
        private String adMark = "none";
        PlaybackState playbackState;
        CharSequence queueTitle;
        List<MediaSession.QueueItem> queue;
        boolean remote;
        AudioAttributes attributes;
        int volumeControl;
        int volumeMax;
        int volume;
        String volumeId;
        Bundle extras;
        int ratingType;

        Session(String packageName, ISessionCallback callback, String tag, Bundle sessionInfo) {
            this.packageName = packageName;
            this.callback = callback;
            this.tag = tag;
            this.sessionInfo = sessionInfo;
            binder.attachInterface(this, "android.media.session.ISession");
            controller = new Controller(this);
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public ISessionController getController() {
            return controller;
        }

        @Override
        public synchronized void setFlags(int flags) {
            this.flags = flags;
        }

        @Override
        public void setActive(boolean active) {
            synchronized (this) {
                this.active = active;
            }
            HostMediaControls.changed(this);
        }

        @Override
        public synchronized void setLaunchPendingIntent(PendingIntent pi) {
            launchIntent = pi;
        }

        @Override
        public void destroySession() {
            synchronized (this) {
                destroyed = true;
                active = false;
                for (ISessionControllerCallback cb : new ArrayList<>(callbacks)) {
                    try {
                        cb.onSessionDestroyed();
                    } catch (RemoteException e) {
                        callbacks.remove(cb);
                    }
                }
                callbacks.clear();
            }
            HostMediaControls.changed(this);
        }

        /** Whether what plays is marked by the app itself as an ad (docs/BLOCKING-PLAN.md, C): how, and never what. */
        private void sayOfAd(MediaMetadata metadata) {
            String mark = "none";
            if (metadata != null) {
                String id = metadata.getString(MediaMetadata.METADATA_KEY_MEDIA_ID);
                if (metadata.getLong("android.media.metadata.ADVERTISEMENT") != 0) mark = "flag";
                else if (id != null && id.contains(":ad:")) mark = "id";
            }
            if (mark.equals(adMark)) return;
            adMark = mark;
            System.err.println("ANDRODOS_MEDIA_SESSION ad=" + mark);
        }

        @Override
        public void setMetadata(MediaMetadata metadata, long duration, String metadataDescription) {
            sayOfAd(metadata);
            List<ISessionControllerCallback> listeners;
            synchronized (this) {
                this.metadata = metadata;
                listeners = new ArrayList<>(callbacks);
            }
            HostMediaControls.changed(this);
            for (ISessionControllerCallback cb : listeners) {
                try {
                    cb.onMetadataChanged(metadata);
                } catch (RemoteException e) {
                    unregister(cb);
                }
            }
        }

        @Override
        public void setPlaybackState(PlaybackState state) {
            List<ISessionControllerCallback> listeners;
            synchronized (this) {
                playbackState = state;
                listeners = new ArrayList<>(callbacks);
            }
            HostMediaControls.changed(this);
            for (ISessionControllerCallback cb : listeners) {
                try {
                    cb.onPlaybackStateChanged(state);
                } catch (RemoteException e) {
                    unregister(cb);
                }
            }
        }

        @Override
        public void sendEvent(String event, Bundle data) {
            for (ISessionControllerCallback cb : listeners()) {
                try {
                    cb.onEvent(event, data);
                } catch (RemoteException e) {
                    unregister(cb);
                }
            }
        }

        /** The queue comes through a binder of its own, in parts when it is long (MediaSession.setQueue). */
        @Override
        public IBinder getBinderForSetQueue() {
            return new ParcelableListBinder<MediaSession.QueueItem>(MediaSession.QueueItem.class,
                    new Consumer<List<MediaSession.QueueItem>>() {
                        @Override
                        public void accept(List<MediaSession.QueueItem> list) {
                            changeQueue(new ArrayList<>(list));
                        }
                    });
        }

        @Override
        public void resetQueue() {
            changeQueue(null);
        }

        private void changeQueue(List<MediaSession.QueueItem> list) {
            synchronized (this) {
                queue = list;
            }
            for (ISessionControllerCallback cb : listeners()) {
                try {
                    cb.onQueueChanged(list == null ? null : new ParceledListSlice<>(list));
                } catch (RemoteException e) {
                    unregister(cb);
                }
            }
        }

        @Override
        public void setQueueTitle(CharSequence title) {
            synchronized (this) {
                queueTitle = title;
            }
            for (ISessionControllerCallback cb : listeners()) {
                try {
                    cb.onQueueTitleChanged(title);
                } catch (RemoteException e) {
                    unregister(cb);
                }
            }
        }

        @Override
        public void setExtras(Bundle extras) {
            synchronized (this) {
                this.extras = extras == null ? null : new Bundle(extras);
            }
            for (ISessionControllerCallback cb : listeners()) {
                try {
                    cb.onExtrasChanged(extras);
                } catch (RemoteException e) {
                    unregister(cb);
                }
            }
        }

        @Override
        public synchronized void setPlaybackToLocal(AudioAttributes attributes) {
            remote = false;
            this.attributes = attributes;
        }

        @Override
        public synchronized void setPlaybackToRemote(int control, int max, String controlId) {
            remote = true;
            volumeControl = control;
            volumeMax = max;
            volumeId = controlId;
        }

        @Override
        public synchronized void setCurrentVolume(int currentVolume) {
            volume = currentVolume;
        }

        private synchronized List<ISessionControllerCallback> listeners() {
            return new ArrayList<>(callbacks);
        }

        @Override
        public synchronized void setRatingType(int type) {
            ratingType = type;
        }

        // (A loop, not a lambda: the host jar's DEX must hold exactly the compiled classes.)
        synchronized void unregister(ISessionControllerCallback cb) {
            for (int i = callbacks.size() - 1; i >= 0; i--) {
                if (callbacks.get(i).asBinder() == cb.asBinder()) {
                    callbacks.remove(i);
                }
            }
        }
    }

    /** The controller of a session: its state, and transport controls sent to its callback. */
    static final class Controller extends ISessionController.Default {
        private final Binder binder = new Binder("android.media.session.ISessionController");
        private final Session session;

        Controller(Session session) {
            this.session = session;
            binder.attachInterface(this, "android.media.session.ISessionController");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public void registerCallback(String packageName, ISessionControllerCallback cb) {
            if (cb == null) {
                return;
            }
            synchronized (session) {
                if (session.destroyed) {
                    return;
                }
                session.unregister(cb);
                session.callbacks.add(cb);
            }
        }

        @Override
        public void unregisterCallback(ISessionControllerCallback cb) {
            if (cb != null) {
                session.unregister(cb);
            }
        }

        @Override
        public String getPackageName() {
            return session.packageName;
        }

        @Override
        public String getTag() {
            return session.tag;
        }

        @Override
        public Bundle getSessionInfo() {
            return session.sessionInfo;
        }

        @Override
        public PendingIntent getLaunchPendingIntent() {
            synchronized (session) {
                return session.launchIntent;
            }
        }

        @Override
        public long getFlags() {
            synchronized (session) {
                return session.flags;
            }
        }

        @Override
        public MediaMetadata getMetadata() {
            synchronized (session) {
                return session.metadata;
            }
        }

        @Override
        public PlaybackState getPlaybackState() {
            synchronized (session) {
                return session.playbackState;
            }
        }

        @Override
        public CharSequence getQueueTitle() {
            synchronized (session) {
                return session.queueTitle;
            }
        }

        @Override
        public Bundle getExtras() {
            synchronized (session) {
                return session.extras;
            }
        }

        @Override
        public int getRatingType() {
            synchronized (session) {
                return session.ratingType;
            }
        }

        @Override
        public ParceledListSlice getQueue() {
            synchronized (session) {
                return session.queue == null ? null : new ParceledListSlice<>(session.queue);
            }
        }

        // Transport controls, as MediaSessionRecord forwards them to the session's callback.
        @Override
        public void play(String packageName) throws RemoteException {
            session.callback.onPlay(packageName, android.os.Process.myPid(), android.os.Process.myUid());
        }

        @Override
        public void pause(String packageName) throws RemoteException {
            session.callback.onPause(packageName, android.os.Process.myPid(), android.os.Process.myUid());
        }

        @Override
        public void stop(String packageName) throws RemoteException {
            session.callback.onStop(packageName, android.os.Process.myPid(), android.os.Process.myUid());
        }

        @Override
        public void next(String packageName) throws RemoteException {
            session.callback.onNext(packageName, android.os.Process.myPid(), android.os.Process.myUid());
        }

        @Override
        public void previous(String packageName) throws RemoteException {
            session.callback.onPrevious(packageName, android.os.Process.myPid(), android.os.Process.myUid());
        }

        @Override
        public void seekTo(String packageName, long pos) throws RemoteException {
            session.callback.onSeekTo(packageName, android.os.Process.myPid(), android.os.Process.myUid(), pos);
        }

        @Override
        public void prepare(String packageName) throws RemoteException {
            session.callback.onPrepare(packageName, android.os.Process.myPid(), android.os.Process.myUid());
        }

        @Override
        public void prepareFromMediaId(String packageName, String mediaId, Bundle extras) throws RemoteException {
            session.callback.onPrepareFromMediaId(packageName, android.os.Process.myPid(), android.os.Process.myUid(), mediaId, extras);
        }

        @Override
        public void prepareFromSearch(String packageName, String query, Bundle extras) throws RemoteException {
            session.callback.onPrepareFromSearch(packageName, android.os.Process.myPid(), android.os.Process.myUid(), query, extras);
        }

        @Override
        public void prepareFromUri(String packageName, Uri uri, Bundle extras) throws RemoteException {
            session.callback.onPrepareFromUri(packageName, android.os.Process.myPid(), android.os.Process.myUid(), uri, extras);
        }

        @Override
        public void playFromMediaId(String packageName, String mediaId, Bundle extras) throws RemoteException {
            session.callback.onPlayFromMediaId(packageName, android.os.Process.myPid(), android.os.Process.myUid(), mediaId, extras);
        }

        @Override
        public void playFromSearch(String packageName, String query, Bundle extras) throws RemoteException {
            session.callback.onPlayFromSearch(packageName, android.os.Process.myPid(), android.os.Process.myUid(), query, extras);
        }

        @Override
        public void playFromUri(String packageName, Uri uri, Bundle extras) throws RemoteException {
            session.callback.onPlayFromUri(packageName, android.os.Process.myPid(), android.os.Process.myUid(), uri, extras);
        }

        @Override
        public void skipToQueueItem(String packageName, long id) throws RemoteException {
            session.callback.onSkipToTrack(packageName, android.os.Process.myPid(), android.os.Process.myUid(), id);
        }

        @Override
        public void fastForward(String packageName) throws RemoteException {
            session.callback.onFastForward(packageName, android.os.Process.myPid(), android.os.Process.myUid());
        }

        @Override
        public void rewind(String packageName) throws RemoteException {
            session.callback.onRewind(packageName, android.os.Process.myPid(), android.os.Process.myUid());
        }

        @Override
        public void rate(String packageName, Rating rating) throws RemoteException {
            session.callback.onRate(packageName, android.os.Process.myPid(), android.os.Process.myUid(), rating);
        }

        @Override
        public void setPlaybackSpeed(String packageName, float speed) throws RemoteException {
            session.callback.onSetPlaybackSpeed(packageName, android.os.Process.myPid(), android.os.Process.myUid(), speed);
        }

        @Override
        public void sendCustomAction(String packageName, String action, Bundle args) throws RemoteException {
            session.callback.onCustomAction(packageName, android.os.Process.myPid(), android.os.Process.myUid(), action, args);
        }

        @Override
        public void sendCommand(String packageName, String command, Bundle args, ResultReceiver cb) throws RemoteException {
            session.callback.onCommand(packageName, android.os.Process.myPid(), android.os.Process.myUid(), command, args, cb);
        }

        @Override
        public boolean sendMediaButton(String packageName, KeyEvent mediaButton) throws RemoteException {
            Intent intent = new Intent(Intent.ACTION_MEDIA_BUTTON);
            intent.putExtra(Intent.EXTRA_KEY_EVENT, mediaButton);
            session.callback.onMediaButtonFromController(packageName, android.os.Process.myPid(), android.os.Process.myUid(), intent);
            return true;
        }

        // The volume: Android's for music, unless the session plays on a device of its own.
        @Override
        public MediaController.PlaybackInfo getVolumeAttributes() {
            synchronized (session) {
                AudioAttributes attributes = session.attributes != null ? session.attributes
                        : new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build();
                if (session.remote) {
                    return new MediaController.PlaybackInfo(MediaController.PlaybackInfo.PLAYBACK_TYPE_REMOTE, session.volumeControl,
                            session.volumeMax, session.volume, attributes, session.volumeId);
                }
                AudioManager audio = audio();
                return new MediaController.PlaybackInfo(MediaController.PlaybackInfo.PLAYBACK_TYPE_LOCAL,
                        VolumeProvider.VOLUME_CONTROL_ABSOLUTE,
                        audio == null ? 0 : audio.getStreamMaxVolume(AudioManager.STREAM_MUSIC),
                        audio == null ? 0 : audio.getStreamVolume(AudioManager.STREAM_MUSIC), attributes, null);
            }
        }

        @Override
        public void adjustVolume(String packageName, String opPackageName, int direction, int flags) throws RemoteException {
            if (session.remote) {
                session.callback.onAdjustVolume(packageName, android.os.Process.myPid(), android.os.Process.myUid(), direction);
            } else if (audio() != null) {
                audio().adjustStreamVolume(AudioManager.STREAM_MUSIC, direction, flags);
            }
        }

        @Override
        public void setVolumeTo(String packageName, String opPackageName, int value, int flags) throws RemoteException {
            if (session.remote) {
                session.callback.onSetVolumeTo(packageName, android.os.Process.myPid(), android.os.Process.myUid(), value);
            } else if (audio() != null) {
                audio().setStreamVolume(AudioManager.STREAM_MUSIC, value, flags);
            }
        }

        private static AudioManager audio() {
            Context context = ActivityThread.currentApplication();
            return context == null ? null : (AudioManager) context.getSystemService(Context.AUDIO_SERVICE);
        }
    }
}
