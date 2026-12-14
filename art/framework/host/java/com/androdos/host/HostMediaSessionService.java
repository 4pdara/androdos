// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.PendingIntent;
import android.content.ComponentName;
import android.media.MediaMetadata;
import android.media.session.ISession;
import android.media.session.ISessionCallback;
import android.media.session.ISessionController;
import android.media.session.ISessionControllerCallback;
import android.media.session.ISessionManager;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.RemoteException;

import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code ISessionManager} ({@code media_session}), which
 * {@link android.media.session.MediaSession} needs: its constructor asks the
 * service for the session's binder and controller (Auxio's and Transistor's
 * playback services failed at start without it, matrix run 49278704350:
 * MediaSessionManager's service was null). The host is the only process: a
 * session is the app's own, kept here as MediaSessionRecord keeps it (flags,
 * metadata, playback state, extras, rating type, launch intent), and its
 * controller reads them back. No other app, notification shade or media key
 * routing exists, so no session is ever offered to another controller: the
 * active session list is empty and no key event is dispatched. Transport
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
        return false;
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
        PendingIntent launchIntent;
        MediaMetadata metadata;
        PlaybackState playbackState;
        CharSequence queueTitle;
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
        public synchronized void setActive(boolean active) {
            this.active = active;
        }

        @Override
        public synchronized void setLaunchPendingIntent(PendingIntent pi) {
            launchIntent = pi;
        }

        @Override
        public synchronized void destroySession() {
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

        @Override
        public void setMetadata(MediaMetadata metadata, long duration, String metadataDescription) {
            List<ISessionControllerCallback> listeners;
            synchronized (this) {
                this.metadata = metadata;
                listeners = new ArrayList<>(callbacks);
            }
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
            for (ISessionControllerCallback cb : listeners) {
                try {
                    cb.onPlaybackStateChanged(state);
                } catch (RemoteException e) {
                    unregister(cb);
                }
            }
        }

        @Override
        public synchronized void setQueueTitle(CharSequence title) {
            queueTitle = title;
        }

        @Override
        public synchronized void setExtras(Bundle extras) {
            this.extras = extras;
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
    }
}
