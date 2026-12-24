// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.media.MediaMetadata;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.view.Gravity;
import android.widget.TextView;

/**
 * A player that shows no sound: a media session that plays, for the buttons of
 * headphones and keyboards (art/framework/MEDIA-HOST.md), driven from outside
 * by scripts/apps-windows-tests.py. "media" is what the session was asked for
 * so far. A second session that is only paused takes no button. Stop ends the
 * session.
 */
final class MediaKeys {
    static final String TITLE = "שיר לבדיקה & <מבחן>";
    static final String ARTIST = "זמרת לבדיקה";
    private static final StringBuilder asked = new StringBuilder();
    private static MediaSession session;
    private static MediaSession other;

    private MediaKeys() {}

    private static void state(MediaSession of, int state) {
        of.setPlaybackState(new PlaybackState.Builder().setState(state, 1000, state == PlaybackState.STATE_PLAYING ? 1 : 0)
                .setActions(PlaybackState.ACTION_PLAY | PlaybackState.ACTION_PAUSE | PlaybackState.ACTION_PLAY_PAUSE | PlaybackState.ACTION_STOP
                        | PlaybackState.ACTION_SKIP_TO_NEXT).build());
    }

    private static MediaSession made(final Activity activity, final String name) {
        final MediaSession made = new MediaSession(activity, "keys" + name);
        made.setCallback(new MediaSession.Callback() {
            private void told(String what) {
                asked.append(asked.length() > 0 ? "," : "").append(name).append(what);
                AppsActivity.record(activity, "media", asked.toString());
            }
            @Override public void onPlay() {
                told("play");
                state(made, PlaybackState.STATE_PLAYING);
            }
            @Override public void onPause() {
                told("pause");
                state(made, PlaybackState.STATE_PAUSED);
            }
            @Override public void onSkipToNext() {
                told("next");
            }
            @Override public void onStop() {
                told("stop");
                made.release();
            }
        });
        return made;
    }

    static void start(Activity activity) {
        TextView view = new TextView(activity);
        view.setText("Media");
        view.setGravity(Gravity.CENTER);
        activity.setContentView(view);
        session = made(activity, "");
        session.setMetadata(new MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_TITLE, TITLE)
                .putString(MediaMetadata.METADATA_KEY_ARTIST, ARTIST).build());
        session.setActive(true);
        state(session, PlaybackState.STATE_PLAYING);
        other = made(activity, "other ");
        other.setActive(true);
        state(other, PlaybackState.STATE_PAUSED);
        AppsActivity.record(activity, "media", "");
    }
}
