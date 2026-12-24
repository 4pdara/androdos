// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.Intent;
import android.media.MediaMetadata;
import android.media.session.PlaybackState;
import android.os.Process;
import android.os.RemoteException;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;

import java.util.ArrayList;
import java.util.List;

/**
 * What MediaSessionService does with the buttons of headphones and keyboards:
 * they go to the media session that played last
 * (art/framework/MEDIA-HOST.md, "The buttons of headphones and keyboards";
 * engine/src/media_controls.cpp). The engine is asked for Windows' controls
 * when the app first plays. Titles are never logged.
 */
final class HostMediaControls {
    /** Who a session is told that a button comes from: the system. */
    static final String SYSTEM = "android";
    private static final int LONGEST = 500;  // characters sent; the engine shows less
    private static final int NEXT = 1;
    private static final int PREVIOUS = 2;

    private static final Object LOCK = new Object();
    private static final List<HostMediaSessionService.Session> sessions = new ArrayList<>();  // the one that played last comes first
    private static boolean started;
    private static boolean changed;

    private HostMediaControls() {}

    /** A session's state, metadata or life changed. */
    static void changed(HostMediaSessionService.Session session) {
        boolean active;
        String status;
        synchronized (session) {
            active = session.active && !session.destroyed;
            status = status(session.playbackState);
        }
        synchronized (LOCK) {
            boolean known = sessions.contains(session);
            if (!active) {
                sessions.remove(session);
            } else if (!known) {
                sessions.add("playing".equals(status) ? 0 : sessions.size(), session);
            } else if ("playing".equals(status) && !session.played) {
                sessions.remove(session);
                sessions.add(0, session);
            }
            session.played = "playing".equals(status);
            if (!started) {
                if (!session.played || !active) {
                    return;  // nothing played yet
                }
                started = true;
                Thread sender = new Thread("AndroDos media") {
                    @Override public void run() {
                        tell();
                    }
                };
                sender.setDaemon(true);
                sender.start();
            }
            changed = true;
            LOCK.notifyAll();
        }
    }

    private static String status(PlaybackState state) {
        if (state == null) {
            return null;
        }
        switch (state.getState()) {
            case PlaybackState.STATE_PLAYING:
            case PlaybackState.STATE_BUFFERING:
            case PlaybackState.STATE_CONNECTING:
            case PlaybackState.STATE_FAST_FORWARDING:
            case PlaybackState.STATE_REWINDING:
            case PlaybackState.STATE_SKIPPING_TO_NEXT:
            case PlaybackState.STATE_SKIPPING_TO_PREVIOUS:
            case PlaybackState.STATE_SKIPPING_TO_QUEUE_ITEM:
                return "playing";
            case PlaybackState.STATE_PAUSED:
                return "paused";
            case PlaybackState.STATE_STOPPED:
                return "stopped";
            default:
                return null;
        }
    }

    /** The session the buttons go to: the one that played last, which may be paused or stopped now. */
    private static HostMediaSessionService.Session current() {
        synchronized (LOCK) {
            for (HostMediaSessionService.Session session : sessions) {
                PlaybackState state;
                synchronized (session) {
                    state = session.playbackState;
                }
                if (status(state) != null) {
                    return session;
                }
            }
            return null;
        }
    }

    private static String text(MediaMetadata metadata, String... keys) {
        for (String key : keys) {
            CharSequence text = metadata == null ? null : metadata.getText(key);
            if (text != null && text.length() > 0) {
                return text.length() > LONGEST ? text.subSequence(0, LONGEST).toString() : text.toString();
            }
        }
        return "";
    }

    /** The message for the engine about what plays now. */
    private static byte[][] message() {
        HostMediaSessionService.Session session = current();
        if (session == null) {
            return new byte[][] {HostChannel.bytes("hide")};
        }
        MediaMetadata metadata;
        PlaybackState state;
        synchronized (session) {
            metadata = session.metadata;
            state = session.playbackState;
        }
        long actions = state.getActions();
        int buttons = ((actions & PlaybackState.ACTION_SKIP_TO_NEXT) != 0 ? NEXT : 0) | ((actions & PlaybackState.ACTION_SKIP_TO_PREVIOUS) != 0 ? PREVIOUS : 0);
        byte[] title = HostChannel.bytes(text(metadata, MediaMetadata.METADATA_KEY_DISPLAY_TITLE, MediaMetadata.METADATA_KEY_TITLE));
        byte[] artist = HostChannel.bytes(text(metadata, MediaMetadata.METADATA_KEY_ARTIST, MediaMetadata.METADATA_KEY_ALBUM_ARTIST,
                MediaMetadata.METADATA_KEY_DISPLAY_SUBTITLE));
        return new byte[][] {HostChannel.bytes("show " + status(state) + " " + buttons + " " + title.length + " " + artist.length + "\n"), title, artist};
    }

    /** The thread that tells the engine: the app never waits for Windows. */
    private static void tell() {
        final HostChannel engine = HostChannel.open("media open");
        HostLog.record("media.controls " + (engine == null ? "none" : "open"));
        if (engine == null) {
            return;
        }
        Thread buttons = new Thread("AndroDos media buttons") {
            @Override public void run() {
                for (String event = engine.event(); event != null; event = engine.event()) {
                    pressed(event);
                }
            }
        };
        buttons.setDaemon(true);
        buttons.start();
        byte[][] before = null;
        while (true) {
            synchronized (LOCK) {
                while (!changed) {
                    try {
                        LOCK.wait();
                    } catch (InterruptedException e) {
                        return;
                    }
                }
                changed = false;
            }
            byte[][] now = message();
            // Players say where they are several times a second: nothing of that is shown.
            if (before != null && java.util.Arrays.deepEquals(before, now)) {
                continue;
            }
            before = now;
            engine.exchange(now);
        }
    }

    /** A button, as MediaSessionService sends it: the key goes down and up. */
    private static void pressed(String button) {
        int code = "play".equals(button) ? KeyEvent.KEYCODE_MEDIA_PLAY : "pause".equals(button) ? KeyEvent.KEYCODE_MEDIA_PAUSE
                : "stop".equals(button) ? KeyEvent.KEYCODE_MEDIA_STOP : "next".equals(button) ? KeyEvent.KEYCODE_MEDIA_NEXT
                : "previous".equals(button) ? KeyEvent.KEYCODE_MEDIA_PREVIOUS : KeyEvent.KEYCODE_UNKNOWN;
        HostMediaSessionService.Session session = current();
        HostLog.record("media.button " + button + (session == null ? " without a session" : ""));
        if (code == KeyEvent.KEYCODE_UNKNOWN || session == null) {
            return;
        }
        long time = SystemClock.uptimeMillis();
        for (int action : new int[] {KeyEvent.ACTION_DOWN, KeyEvent.ACTION_UP}) {
            Intent intent = new Intent(Intent.ACTION_MEDIA_BUTTON);
            intent.putExtra(Intent.EXTRA_KEY_EVENT, new KeyEvent(time, time, action, code, 0, 0, -1, 0, 0, InputDevice.SOURCE_KEYBOARD));
            try {
                session.callback.onMediaButton(SYSTEM, Process.myPid(), Process.SYSTEM_UID, intent, 0, null);
            } catch (RemoteException e) {
                HostLog.record("media.button failed");
            }
        }
    }
}
