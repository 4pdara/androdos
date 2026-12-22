// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.media.AudioDeviceInfo;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioRecordingConfiguration;
import android.media.AudioTimestamp;
import android.media.MediaCodec;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.media.MediaRecorder;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.ShortBuffer;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * The microphone (art/framework/MEDIA-HOST.md): refused before the Windows
 * user allowed it, and afterwards the engine's test tone
 * (ANDRODOS_MICROPHONE_TEST=1: 1000 Hz from the recording's first frame, a
 * quarter of full scale in the first channel, half of that in the second)
 * through AudioRecord and MediaRecorder. scripts/microphone-windows-tests.py
 * answers the question and closes the app while it records.
 */
final class Microphone {
    static final int REQUEST = 31;
    private static final int RATE = 44100;
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static AudioRecord open;  // recording when the app is closed

    private Microphone() {}

    private interface Check {
        /** null when right, else what was wrong. */
        String run() throws Exception;
    }

    private static void check(Activity activity, String name, Check check) {
        String result;
        try {
            result = check.run();
        } catch (Throwable e) {
            result = String.valueOf(e);
        }
        AppsActivity.record(activity, name, result == null ? "ok" : result);
    }

    /** "ask": not allowed yet, the test tone. Else: allowed before, and whatever microphone the PC has. */
    static void start(final Activity activity, final boolean ask) {
        TextView view = new TextView(activity);
        view.setText("Microphone");
        activity.setContentView(view);
        main.postDelayed(new Runnable() {
            @Override public void run() {
                if (ask) {
                    refused(activity);
                    activity.requestPermissions(new String[] {Manifest.permission.RECORD_AUDIO}, REQUEST);
                } else {
                    background(new Runnable() {
                        @Override public void run() {
                            real(activity);
                        }
                    });
                }
            }
        }, 1500);
    }

    private static void background(Runnable work) {
        new Thread(work, "microphone").start();
    }

    @SuppressWarnings("MissingPermission")
    private static AudioRecord recorder(int source, int rate, int channels, int encoding, int buffers) {
        int mask = channels == 1 ? AudioFormat.CHANNEL_IN_MONO : AudioFormat.CHANNEL_IN_STEREO;
        return new AudioRecord(source, rate, mask, encoding, Math.max(AudioRecord.getMinBufferSize(rate, mask, encoding) * buffers, 4096));
    }

    private static String input(Activity activity) {
        for (AudioDeviceInfo device : activity.getSystemService(AudioManager.class).getDevices(AudioManager.GET_DEVICES_INPUTS)) {
            if (device.getType() == AudioDeviceInfo.TYPE_BUILTIN_MIC && device.isSource()) {
                return null;
            }
        }
        return "no microphone in the input devices";
    }

    private static void refused(final Activity activity) {
        check(activity, "listed", new Check() {
            @Override public String run() {
                return activity.getPackageManager().hasSystemFeature(PackageManager.FEATURE_MICROPHONE) ? input(activity) : "no feature";
            }
        });
        check(activity, "refused_record", new Check() {
            @Override public String run() {
                AudioRecord record = recorder(MediaRecorder.AudioSource.MIC, RATE, 1, AudioFormat.ENCODING_PCM_16BIT, 2);
                try {
                    if (record.getState() != AudioRecord.STATE_UNINITIALIZED) {
                        return "state " + record.getState();
                    }
                    record.startRecording();
                    return "recording";
                } catch (IllegalStateException e) {
                    return null;
                } finally {
                    record.release();
                }
            }
        });
        check(activity, "refused_recorder", new Check() {
            @Override public String run() {
                MediaRecorder recorder = new MediaRecorder(activity);
                try {
                    recorder.setAudioSource(MediaRecorder.AudioSource.MIC);
                    return "accepted";
                } catch (RuntimeException e) {
                    return null;  // "setAudioSource failed."
                } finally {
                    recorder.release();
                }
            }
        });
    }

    static void result(final Activity activity, int[] results) {
        AppsActivity.record(activity, "answer", results.length == 1 && results[0] == PackageManager.PERMISSION_GRANTED ? "ok" : "not granted");
        background(new Runnable() {
            @Override public void run() {
                allowed(activity);
            }
        });
    }

    /** The tone's sample, of 1.0. */
    private static double tone(long frame, int rate, int channel) {
        return 0.25 / (channel + 1) * Math.sin(2 * Math.PI * 1000 * (frame % rate) / rate);
    }

    private static void allowed(final Activity activity) {
        check(activity, "tone_short", new Check() {
            @Override public String run() {
                AudioRecord record = recorder(MediaRecorder.AudioSource.MIC, RATE, 1, AudioFormat.ENCODING_PCM_16BIT, 4);
                try {
                    if (record.getState() != AudioRecord.STATE_INITIALIZED || record.getAudioSessionId() <= 0 || record.getSampleRate() != RATE) {
                        return "state " + record.getState() + " session " + record.getAudioSessionId();
                    }
                    record.startRecording();
                    if (record.getRecordingState() != AudioRecord.RECORDSTATE_RECORDING) {
                        return "not recording";
                    }
                    short[] sound = new short[RATE];  // a second
                    int count = record.read(sound, 0, sound.length);
                    if (count != sound.length) {
                        return "read " + count;
                    }
                    for (int i = 0; i < count; i++) {
                        if (Math.abs(sound[i] - tone(i, RATE, 0) * 32768) > 1.01) {
                            return "sample " + i + ": " + sound[i] + ", expected " + tone(i, RATE, 0) * 32768;
                        }
                    }
                    AudioTimestamp time = new AudioTimestamp();
                    int stamped = record.getTimestamp(time, AudioTimestamp.TIMEBASE_MONOTONIC);
                    if (stamped != AudioRecord.SUCCESS || time.framePosition <= 0 || Math.abs(System.nanoTime() - time.nanoTime) > 2000000000L) {
                        return "timestamp " + stamped + " " + time.framePosition + " " + time.nanoTime;
                    }
                    AudioDeviceInfo routed = record.getRoutedDevice();
                    if (routed == null || routed.getType() != AudioDeviceInfo.TYPE_BUILTIN_MIC) {
                        return "routed to " + routed;
                    }
                    List<AudioRecordingConfiguration> now = activity.getSystemService(AudioManager.class).getActiveRecordingConfigurations();
                    if (now.size() != 1 || now.get(0).getClientAudioSessionId() != record.getAudioSessionId()) {
                        return now.size() + " recordings";
                    }
                    record.stop();
                    return record.getRecordingState() == AudioRecord.RECORDSTATE_STOPPED
                            && activity.getSystemService(AudioManager.class).getActiveRecordingConfigurations().isEmpty() ? null : "not stopped";
                } finally {
                    record.release();
                }
            }
        });
        check(activity, "tone_float", new Check() {
            @Override public String run() {
                // Stereo floats into a direct buffer, by hand in small pieces.
                AudioRecord record = recorder(MediaRecorder.AudioSource.VOICE_RECOGNITION, 48000, 2, AudioFormat.ENCODING_PCM_FLOAT, 4);
                try {
                    record.startRecording();
                    ByteBuffer sound = ByteBuffer.allocateDirect(480 * 8).order(ByteOrder.nativeOrder());
                    for (int block = 0; block < 50; block++) {
                        sound.clear();
                        int count = record.read(sound, sound.capacity());
                        if (count != sound.capacity()) {
                            return "read " + count;
                        }
                        for (int i = 0; i < 480; i++) {
                            for (int channel = 0; channel < 2; channel++) {
                                float value = sound.getFloat((i * 2 + channel) * 4);
                                if (Math.abs(value - tone(block * 480L + i, 48000, channel)) > 0.0001) {
                                    return "frame " + (block * 480 + i) + " channel " + channel + ": " + value;
                                }
                            }
                        }
                    }
                    return null;
                } finally {
                    record.release();
                }
            }
        });
        check(activity, "not_blocking", new Check() {
            @Override public String run() throws Exception {
                AudioRecord record = recorder(MediaRecorder.AudioSource.VOICE_COMMUNICATION, 16000, 1, AudioFormat.ENCODING_PCM_16BIT, 4);
                try {
                    record.startRecording();
                    byte[] sound = new byte[320000];  // ten seconds
                    long before = System.nanoTime();
                    int count = record.read(sound, 0, sound.length, AudioRecord.READ_NON_BLOCKING), total = Math.max(count, 0);
                    if (count < 0 || count >= sound.length || System.nanoTime() - before > 1000000000L) {
                        return "read " + count;
                    }
                    for (int i = 0; i < 100 && total < 6400; i++) {
                        Thread.sleep(10);
                        total += Math.max(0, record.read(sound, total, sound.length - total, AudioRecord.READ_NON_BLOCKING));
                    }
                    ShortBuffer samples = ByteBuffer.wrap(sound).order(ByteOrder.nativeOrder()).asShortBuffer();
                    for (int i = 0; i < Math.min(total, 6400) / 2; i++) {
                        if (Math.abs(samples.get(i) - tone(i, 16000, 0) * 32768) > 1.01) {
                            return "sample " + i + ": " + samples.get(i);
                        }
                    }
                    return total >= 6400 ? null : "only " + total + " bytes in a second";
                } finally {
                    record.release();
                }
            }
        });
        check(activity, "callbacks", new Check() {
            @Override public String run() throws Exception {
                HandlerThread thread = new HandlerThread("positions");
                thread.start();
                AudioRecord record = recorder(MediaRecorder.AudioSource.MIC, RATE, 1, AudioFormat.ENCODING_PCM_16BIT, 4);
                try {
                    final CountDownLatch marker = new CountDownLatch(1);
                    final AtomicInteger periods = new AtomicInteger();
                    record.setRecordPositionUpdateListener(new AudioRecord.OnRecordPositionUpdateListener() {
                        @Override public void onMarkerReached(AudioRecord recorder) {
                            marker.countDown();
                        }
                        @Override public void onPeriodicNotification(AudioRecord recorder) {
                            periods.incrementAndGet();
                        }
                    }, new Handler(thread.getLooper()));
                    if (record.setNotificationMarkerPosition(RATE / 2) != AudioRecord.SUCCESS || record.setPositionNotificationPeriod(RATE / 10) != AudioRecord.SUCCESS) {
                        return "positions refused";
                    }
                    record.startRecording();
                    short[] sound = new short[RATE];
                    record.read(sound, 0, sound.length);
                    boolean reached = marker.await(5, TimeUnit.SECONDS);
                    Thread.sleep(200);
                    int count = periods.get();
                    return reached && count >= 8 && count <= 14 ? null : "marker " + reached + " periods " + count;
                } finally {
                    record.release();
                    thread.quitSafely();
                }
            }
        });
        check(activity, "recorder_mp4", new Check() {
            @Override public String run() throws Exception {
                File file = new File(activity.getFilesDir(), "tone.m4a");
                MediaRecorder recorder = prepared(activity, file, MediaRecorder.OutputFormat.MPEG_4, 44100, 96000, 0, null);
                recorder.start();
                recorder.getMaxAmplitude();  // measured from here on
                Thread.sleep(2000);
                int loudest = recorder.getMaxAmplitude();
                recorder.stop();
                recorder.release();
                return Math.abs(loudest - 8192) > 2 ? "amplitude " + loudest : decoded(file, 44100, 1.5, 4);
            }
        });
        check(activity, "recorder_pause", new Check() {
            @Override public String run() throws Exception {
                File file = new File(activity.getFilesDir(), "tone.3gp");
                MediaRecorder recorder = prepared(activity, file, MediaRecorder.OutputFormat.THREE_GPP, 16000, 32000, 0, null);
                recorder.start();
                Thread.sleep(1000);
                recorder.pause();
                Thread.sleep(3000);
                recorder.resume();
                Thread.sleep(1000);
                recorder.stop();
                recorder.release();
                return decoded(file, 16000, 1.2, 3.5);
            }
        });
        check(activity, "recorder_limit", new Check() {
            @Override public String run() throws Exception {
                final AtomicInteger said = new AtomicInteger();
                final CountDownLatch end = new CountDownLatch(1);
                File file = new File(activity.getFilesDir(), "short.m4a");
                final MediaRecorder recorder = prepared(activity, file, MediaRecorder.OutputFormat.MPEG_4, 44100, 64000, 1000, new MediaRecorder.OnInfoListener() {
                    @Override public void onInfo(MediaRecorder from, int what, int extra) {
                        said.set(what);
                        end.countDown();
                    }
                });
                recorder.start();
                boolean ended = end.await(10, TimeUnit.SECONDS);
                recorder.stop();
                recorder.release();
                return ended && said.get() == MediaRecorder.MEDIA_RECORDER_INFO_MAX_DURATION_REACHED ? decoded(file, 44100, 0.9, 1.2) : "info " + said.get();
            }
        });
        check(activity, "recorder_amr", new Check() {
            @Override public String run() {
                // No AMR encoder here: prepare() says so, as on a device without one.
                MediaRecorder recorder = new MediaRecorder(activity);
                try {
                    recorder.setAudioSource(MediaRecorder.AudioSource.MIC);
                    recorder.setOutputFormat(MediaRecorder.OutputFormat.THREE_GPP);
                    recorder.setAudioEncoder(MediaRecorder.AudioEncoder.AMR_NB);
                    recorder.setOutputFile(new File(activity.getFilesDir(), "amr.3gp"));
                    recorder.prepare();
                    return "prepared";
                } catch (IOException e) {
                    return null;
                } finally {
                    recorder.release();
                }
            }
        });
        check(activity, "left_open", new Check() {
            @Override public String run() {
                open = recorder(MediaRecorder.AudioSource.MIC, RATE, 1, AudioFormat.ENCODING_PCM_16BIT, 4);
                open.startRecording();
                short[] sound = new short[4410];
                int count = open.read(sound, 0, sound.length);
                return count == sound.length ? null : "read " + count;
            }
        });
        AppsActivity.record(activity, "microphone_end", "ok");
        // An app that goes on recording until it is closed. The user takes the permission back meanwhile: silence.
        short[] sound = new short[4410];
        boolean silenced = false;
        while (open.read(sound, 0, sound.length) > 0) {
            boolean silent = true;
            for (short sample : sound) {
                silent &= sample == 0;
            }
            if (silent && !silenced) {
                silenced = true;
                AppsActivity.record(activity, "silenced", "ok");
            }
        }
    }

    private static MediaRecorder prepared(Activity activity, File file, int format, int rate, int bits, int limit, MediaRecorder.OnInfoListener listener) throws IOException {
        MediaRecorder recorder = new MediaRecorder(activity);
        recorder.setOnInfoListener(listener);
        recorder.setAudioSource(MediaRecorder.AudioSource.MIC);
        recorder.setOutputFormat(format);
        recorder.setAudioEncoder(MediaRecorder.AudioEncoder.AAC);
        recorder.setAudioSamplingRate(rate);
        recorder.setAudioEncodingBitRate(bits);
        recorder.setAudioChannels(1);
        if (limit > 0) {
            recorder.setMaxDuration(limit);
        }
        recorder.setOutputFile(file);
        recorder.prepare();
        return recorder;
    }

    /** null when the file is an AAC track of the tone, of about the length said. */
    private static String decoded(File file, int rate, double shortest, double longest) throws IOException {
        MediaExtractor extractor = new MediaExtractor();
        extractor.setDataSource(file.getPath());
        if (extractor.getTrackCount() != 1) {
            return extractor.getTrackCount() + " tracks";
        }
        MediaFormat format = extractor.getTrackFormat(0);
        if (!MediaFormat.MIMETYPE_AUDIO_AAC.equals(format.getString(MediaFormat.KEY_MIME)) || format.getInteger(MediaFormat.KEY_SAMPLE_RATE) != rate) {
            return format.toString();
        }
        extractor.selectTrack(0);
        MediaCodec codec = MediaCodec.createDecoderByType(MediaFormat.MIMETYPE_AUDIO_AAC);
        codec.configure(format, null, null, 0);
        codec.start();
        int channels = format.getInteger(MediaFormat.KEY_CHANNEL_COUNT), frames = 0;
        double[] sound = new double[rate * 10];
        MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
        boolean fed = false;
        long limit = System.nanoTime() + 30000000000L;
        while (System.nanoTime() < limit) {
            int in = fed ? -1 : codec.dequeueInputBuffer(10000);
            if (in >= 0) {
                int size = extractor.readSampleData(codec.getInputBuffer(in), 0);
                fed = size < 0;
                codec.queueInputBuffer(in, 0, Math.max(size, 0), fed ? 0 : extractor.getSampleTime(), fed ? MediaCodec.BUFFER_FLAG_END_OF_STREAM : 0);
                extractor.advance();
            }
            int out = codec.dequeueOutputBuffer(info, 10000);
            if (out == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                channels = codec.getOutputFormat().getInteger(MediaFormat.KEY_CHANNEL_COUNT);
            } else if (out >= 0) {
                ByteBuffer data = codec.getOutputBuffer(out);
                data.position(info.offset).limit(info.offset + info.size);
                ShortBuffer samples = data.order(ByteOrder.nativeOrder()).asShortBuffer();
                for (int i = 0; i + channels <= samples.remaining() && frames < sound.length; i += channels) {
                    sound[frames++] = samples.get(i) / 32768.0;
                }
                codec.releaseOutputBuffer(out, false);
                if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                    break;
                }
            }
        }
        codec.release();
        extractor.release();
        double seconds = (double) frames / rate;
        // The level of 1000 Hz in a quarter of a second near the start, whole periods, after the encoder's start.
        int from = rate / 4, count = rate / 4;
        double sine = 0, cosine = 0;
        for (int i = 0; i < count; i++) {
            sine += sound[from + i] * Math.sin(2 * Math.PI * 1000 * i / rate);
            cosine += sound[from + i] * Math.cos(2 * Math.PI * 1000 * i / rate);
        }
        double level = Math.hypot(sine, cosine) * 2 / count;
        return seconds >= shortest && seconds <= longest && Math.abs(level - 0.25) < 0.03 ? null : seconds + " seconds, level " + level;
    }

    /** Allowed, without the test tone: a PC with a microphone, or without one, as CI's. */
    private static void real(final Activity activity) {
        check(activity, "real", new Check() {
            @Override public String run() {
                boolean listed = activity.getPackageManager().hasSystemFeature(PackageManager.FEATURE_MICROPHONE);
                AppsActivity.record(activity, "real_present", String.valueOf(listed));
                boolean input = input(activity) == null;
                AudioRecord record = recorder(MediaRecorder.AudioSource.MIC, RATE, 1, AudioFormat.ENCODING_PCM_16BIT, 4);
                try {
                    boolean initialized = record.getState() == AudioRecord.STATE_INITIALIZED;
                    if (input != listed || initialized != listed) {
                        return "feature " + listed + " input " + input + " initialized " + initialized;
                    }
                    if (!listed) {
                        return null;
                    }
                    record.startRecording();
                    int count = record.read(new short[RATE / 2], 0, RATE / 2);
                    return count == RATE / 2 ? null : "read " + count;
                } finally {
                    record.release();
                }
            }
        });
        AppsActivity.record(activity, "microphone_end", "ok");
    }
}
