// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.media.AudioFormat;
import android.media.AudioRecordingConfiguration;
import android.media.MediaRecorder;
import android.media.audiofx.AudioEffect;
import android.os.Looper;
import android.os.Process;

import java.util.ArrayList;
import java.util.List;

/**
 * The app's use of the PC's microphone (art/framework/MEDIA-HOST.md, "The
 * microphone"): whether it may record, and which of its recordings run now.
 * The native AudioRecord (audio_record.cpp) asks and tells; the engine records
 * and checks the user's decision itself (engine/src/microphone.cpp).
 */
final class HostMicrophone {
    private static final Object LOCK = new Object();
    private static final List<AudioRecordingConfiguration> active = new ArrayList<>();
    private static boolean asking;

    private HostMicrophone() {}

    private static native boolean nativePresent();

    /** Whether Windows has a capture device now; false in a run without the media runtime. */
    static boolean present() {
        try {
            return nativePresent();
        } catch (UnsatisfiedLinkError e) {
            return false;
        }
    }

    /**
     * Called by the native AudioRecord when the app makes one. An app for API 22
     * or older is asked about here, which waits for the user; its main thread
     * does not wait, so a recorder made there fails until the user answered.
     */
    private static boolean allowed() {
        final int uid = Process.myUid();
        if (Looper.myLooper() != Looper.getMainLooper()
                || !HostPermissions.holds(Manifest.permission.RECORD_AUDIO, uid)
                || !HostDeviceAccess.UNASKED.equals(HostDeviceAccess.check(HostDeviceAccess.MICROPHONE))) {
            return HostDeviceAccess.use(Manifest.permission.RECORD_AUDIO, uid);
        }
        synchronized (LOCK) {
            if (asking) {
                return false;
            }
            asking = true;
        }
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                try {
                    HostDeviceAccess.use(Manifest.permission.RECORD_AUDIO, uid);
                } finally {
                    synchronized (LOCK) {
                        asking = false;
                    }
                }
            }
        }, "AndroDos microphone");
        thread.setDaemon(true);
        thread.start();
        return false;
    }

    /** Called by the native AudioRecord when it started ({@code on}) or stopped recording. */
    private static void recording(int port, int session, int source, int rate, int channels, int encoding, boolean on) {
        AudioFormat format = new AudioFormat.Builder().setEncoding(encoding).setSampleRate(rate)
                .setChannelMask(channels == 1 ? AudioFormat.CHANNEL_IN_MONO : AudioFormat.CHANNEL_IN_STEREO).build();
        List<AudioRecordingConfiguration> now;
        synchronized (LOCK) {
            for (int i = active.size() - 1; i >= 0; i--) {
                if (active.get(i).getClientPortId() == port) {
                    active.remove(i);
                }
            }
            if (on) {
                active.add(new AudioRecordingConfiguration(Process.myUid(), session, source, format, format,
                        0 /* patchHandle: no audio patches */, HostPermissions.packageName(), port, false,
                        source, new AudioEffect.Descriptor[0], new AudioEffect.Descriptor[0]));
            }
            now = new ArrayList<>(active);
        }
        HostLog.record("audio.recording port=" + port + " source=" + MediaRecorder.toLogFriendlyAudioSource(source)
                + " rate=" + rate + " channels=" + channels + " active=" + on);
        HostAudioService.recordingChanged(now);
    }

    /** The recordings that run now (one app's process: all are its own). */
    static List<AudioRecordingConfiguration> recordings() {
        synchronized (LOCK) {
            return new ArrayList<>(active);
        }
    }
}
