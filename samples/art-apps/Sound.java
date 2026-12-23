// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTimestamp;
import android.media.AudioTrack;
import android.os.SystemClock;

/**
 * Eight seconds of sound while the output device goes away or comes late
 * (art/framework/MEDIA-HOST.md, "The output device"; ANDRODOS_AUDIO_TEST):
 * what was played goes on in real time, and never back.
 */
final class Sound {
    private static final int RATE = 48000;
    private static final int SECONDS = 8;
    private static int noisy;

    private Sound() {}

    static void start(final Activity activity) {
        activity.registerReceiver(new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                AppsActivity.record(activity, "noisy", String.valueOf(++noisy));
            }
        }, new IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY));
        new Thread("sound") {
            @Override public void run() {
                try {
                    play(activity);
                } catch (Throwable e) {
                    AppsActivity.record(activity, "sound_error", String.valueOf(e));
                }
                AppsActivity.record(activity, "sound_end", "1");
            }
        }.start();
    }

    private static void play(final Activity activity) throws Exception {
        final AudioTrack track = new AudioTrack.Builder()
                .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build())
                .setAudioFormat(new AudioFormat.Builder().setSampleRate(RATE).setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
                .setBufferSizeInBytes(RATE / 5 * 4).build();
        final Thread writer = new Thread("sound writer") {
            @Override public void run() {
                short[] part = new short[RATE / 50 * 2];
                for (int at = 0; at < RATE * SECONDS; at += part.length / 2) {
                    for (int i = 0; i < part.length; i++) {
                        part[i] = (short) (2000 * Math.sin((at + i / 2) * 2 * Math.PI * 440 / RATE));
                    }
                    if (track.write(part, 0, part.length) != part.length) {
                        AppsActivity.record(activity, "sound_error", "write");
                        return;
                    }
                }
            }
        };
        track.play();
        writer.start();
        AudioTimestamp stamp = new AudioTimestamp();
        long began = SystemClock.elapsedRealtimeNanos();
        long moved = began;
        long longest = 0;
        long first = -1;
        long firstAt = 0;
        long head = 0;
        long headAt = 0;
        long stamped = 0;
        long stampAt = 0;
        int back = 0;
        int stamps = 0;
        // To a little before the end: there the sound runs out as it should.
        while (head < RATE * (SECONDS - 1) && SystemClock.elapsedRealtimeNanos() - began < 30_000_000_000L) {
            long now = SystemClock.elapsedRealtimeNanos();
            long position = track.getPlaybackHeadPosition() & 0xffffffffL;
            back += position < head ? 1 : 0;
            if (position != head) {
                if (first < 0) {
                    first = position;
                    firstAt = now;
                } else {
                    longest = Math.max(longest, now - moved);
                }
                moved = now;
                head = position;
                headAt = now;
            }
            if (track.getTimestamp(stamp)) {
                back += stamp.framePosition < stamped || stamp.nanoTime < stampAt ? 1 : 0;
                stamped = stamp.framePosition;
                stampAt = stamp.nanoTime;
                stamps++;
            }
            Thread.sleep(10);
        }
        AppsActivity.record(activity, "sound_frames", String.valueOf(head - first));
        AppsActivity.record(activity, "sound_ms", String.valueOf((headAt - firstAt) / 1000000));
        AppsActivity.record(activity, "sound_longest_ms", String.valueOf(longest / 1000000));
        AppsActivity.record(activity, "sound_back", String.valueOf(back));
        AppsActivity.record(activity, "sound_stamps", String.valueOf(stamps));
        writer.join();
        track.stop();
        track.release();
    }
}
