package com.androdos.resourcefixture;

// Audio as an app plays it: android.media.AudioTrack (streaming and static
// buffers), position callbacks and AudioManager basics (volume, focus,
// output properties). The tone is integer-generated, so its SHA-256 is known
// in advance; the host audio server reports the SHA-256 of what it received
// (art/framework/MEDIA-HOST.md) and the Windows test compares them.
final class AudioProbe {
    static final int RATE = 48000;
    static final int FRAMES = 24000;        // 0.5 s of 16-bit stereo
    static final int PERIOD = 4800;         // periodic position callbacks: 5
    static final int STATIC_RATE = 44100;
    static final int STATIC_FRAMES = 4800;  // a short static (SoundPool-like) mono clip

    private AudioProbe() {}

    /** A 480 Hz triangle wave on the left, its inverse at half level on the right. */
    static short[] tone() {
        short[] samples = new short[FRAMES * 2];
        for (int i = 0; i < FRAMES; i++) {
            int phase = i % 100;
            int left = (phase < 50 ? phase : 100 - phase) * 655 - 16375;
            samples[2 * i] = (short) left;
            samples[2 * i + 1] = (short) (-left / 2);
        }
        return samples;
    }

    /** A 441 Hz square-ish clip (mono) for the static track. */
    static short[] clip() {
        short[] samples = new short[STATIC_FRAMES];
        for (int i = 0; i < STATIC_FRAMES; i++) {
            samples[i] = (short) ((i / 50) % 2 == 0 ? 6000 + i : -6000 - i);
        }
        return samples;
    }

    static String sha256(short[] samples) throws Exception {
        byte[] bytes = new byte[samples.length * 2];
        for (int i = 0; i < samples.length; i++) {
            bytes[2 * i] = (byte) samples[i];
            bytes[2 * i + 1] = (byte) (samples[i] >> 8);
        }
        StringBuilder hex = new StringBuilder();
        for (byte b : java.security.MessageDigest.getInstance("SHA-256").digest(bytes)) {
            hex.append(String.format("%02x", b & 0xff));
        }
        return hex.toString();
    }

    private static final class Positions implements android.media.AudioTrack.OnPlaybackPositionUpdateListener {
        final java.util.concurrent.CountDownLatch marker = new java.util.concurrent.CountDownLatch(1);
        volatile int markerAt = -1;
        final java.util.concurrent.atomic.AtomicInteger periods = new java.util.concurrent.atomic.AtomicInteger();
        volatile boolean mainThread = true;
        @Override public void onMarkerReached(android.media.AudioTrack track) {
            markerAt = track.getPlaybackHeadPosition();
            mainThread &= android.os.Looper.myLooper() == android.os.Looper.getMainLooper();
            marker.countDown();
        }
        @Override public void onPeriodicNotification(android.media.AudioTrack track) {
            mainThread &= android.os.Looper.myLooper() == android.os.Looper.getMainLooper();
            periods.incrementAndGet();
        }
    }

    private static final class FocusEvents implements android.media.AudioManager.OnAudioFocusChangeListener {
        final java.util.List<Integer> changes = java.util.Collections.synchronizedList(new java.util.ArrayList<Integer>());
        @Override public void onAudioFocusChange(int change) {
            changes.add(change);
        }
    }

    static String run(android.content.Context context) throws Exception {
        StringBuilder result = new StringBuilder();
        android.os.Handler main = new android.os.Handler(android.os.Looper.getMainLooper());
        android.media.AudioManager audio = context.getSystemService(android.media.AudioManager.class);
        android.media.AudioAttributes media = new android.media.AudioAttributes.Builder()
                .setUsage(android.media.AudioAttributes.USAGE_MEDIA)
                .setContentType(android.media.AudioAttributes.CONTENT_TYPE_MUSIC).build();
        // Audio focus: the app's player takes it, a transient request (an
        // announcement) takes it over and gives it back.
        FocusEvents player = new FocusEvents(), announcement = new FocusEvents();
        android.media.AudioFocusRequest playerFocus = new android.media.AudioFocusRequest.Builder(android.media.AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(media).setOnAudioFocusChangeListener(player, main).build();
        int focus = audio.requestAudioFocus(playerFocus);

        int minBuffer = android.media.AudioTrack.getMinBufferSize(RATE, android.media.AudioFormat.CHANNEL_OUT_STEREO,
                android.media.AudioFormat.ENCODING_PCM_16BIT);
        android.media.AudioTrack track = new android.media.AudioTrack.Builder()
                .setAudioAttributes(media)
                .setAudioFormat(new android.media.AudioFormat.Builder().setSampleRate(RATE)
                        .setChannelMask(android.media.AudioFormat.CHANNEL_OUT_STEREO)
                        .setEncoding(android.media.AudioFormat.ENCODING_PCM_16BIT).build())
                .setBufferSizeInBytes(minBuffer * 2)
                .setTransferMode(android.media.AudioTrack.MODE_STREAM).build();
        result.append("track=").append(track.getState() == android.media.AudioTrack.STATE_INITIALIZED ? "initialized" : "state" + track.getState());
        Positions positions = new Positions();
        track.setPlaybackPositionUpdateListener(positions, main);
        track.setNotificationMarkerPosition(FRAMES);
        track.setPositionNotificationPeriod(PERIOD);
        track.play();
        result.append(" play=").append(track.getPlayState() == android.media.AudioTrack.PLAYSTATE_PLAYING ? "playing" : "state" + track.getPlayState());
        short[] samples = tone();
        int written = 0;
        while (written < samples.length) {
            int count = track.write(samples, written, Math.min(4800, samples.length - written));
            if (count <= 0) {
                break;
            }
            written += count;
        }
        result.append(" written=").append(written / 2);
        boolean reached = positions.marker.await(10, java.util.concurrent.TimeUnit.SECONDS);
        long end = System.currentTimeMillis() + 2000;
        while (positions.periods.get() < FRAMES / PERIOD && System.currentTimeMillis() < end) {
            Thread.sleep(20);
        }
        result.append(" marker=").append(reached ? positions.markerAt : -1);
        result.append(" periods=").append(positions.periods.get());
        result.append(" main=").append(positions.mainThread);
        result.append(" position=").append(track.getPlaybackHeadPosition());
        android.media.AudioTimestamp timestamp = new android.media.AudioTimestamp();
        boolean stamped = track.getTimestamp(timestamp);
        result.append(" timestamp=").append(stamped && timestamp.framePosition == FRAMES
                && Math.abs(System.nanoTime() - timestamp.nanoTime) < 5_000_000_000L ? "ok" : stamped + "/" + timestamp.framePosition);
        result.append(" music-active=").append(audio.isMusicActive());
        // The announcement interrupts the player, then gives focus back.
        android.media.AudioFocusRequest announcementFocus = new android.media.AudioFocusRequest.Builder(
                android.media.AudioManager.AUDIOFOCUS_GAIN_TRANSIENT).setAudioAttributes(media)
                .setOnAudioFocusChangeListener(announcement, main).build();
        int transientFocus = audio.requestAudioFocus(announcementFocus);
        audio.abandonAudioFocusRequest(announcementFocus);
        end = System.currentTimeMillis() + 2000;
        while (player.changes.size() < 2 && System.currentTimeMillis() < end) {
            Thread.sleep(20);
        }
        track.stop();
        result.append(" stopped=").append(track.getPlayState() == android.media.AudioTrack.PLAYSTATE_STOPPED
                ? String.valueOf(track.getPlaybackHeadPosition()) : "state" + track.getPlayState());
        track.release();
        result.append(" released=").append(track.getState() == android.media.AudioTrack.STATE_UNINITIALIZED);
        result.append(" focus=").append(focus == android.media.AudioManager.AUDIOFOCUS_REQUEST_GRANTED
                && transientFocus == android.media.AudioManager.AUDIOFOCUS_REQUEST_GRANTED ? "granted" : focus + "/" + transientFocus);
        result.append(" focus-changes=").append(player.changes);
        result.append(" abandon=").append(audio.abandonAudioFocusRequest(playerFocus) == android.media.AudioManager.AUDIOFOCUS_REQUEST_GRANTED
                ? "granted" : "failed");
        result.append(" volume=").append(audio.getStreamVolume(android.media.AudioManager.STREAM_MUSIC))
                .append('/').append(audio.getStreamMaxVolume(android.media.AudioManager.STREAM_MUSIC));
        result.append(" rate=").append(audio.getProperty(android.media.AudioManager.PROPERTY_OUTPUT_SAMPLE_RATE));
        result.append(" frames-per-buffer=").append(audio.getProperty(android.media.AudioManager.PROPERTY_OUTPUT_FRAMES_PER_BUFFER));
        result.append(" sha256=").append(sha256(samples));
        // Let the host server finish the stream track's burst before the next track.
        Thread.sleep(300);
        result.append(' ').append(runStatic(main));
        return result.toString();
    }

    /** A static (MODE_STATIC) mono track at 44.1 kHz: resampled to the 48 kHz output. */
    static String runStatic(android.os.Handler main) throws Exception {
        short[] clip = clip();
        android.media.AudioTrack track = new android.media.AudioTrack.Builder()
                .setAudioAttributes(new android.media.AudioAttributes.Builder()
                        .setUsage(android.media.AudioAttributes.USAGE_GAME).build())
                .setAudioFormat(new android.media.AudioFormat.Builder().setSampleRate(STATIC_RATE)
                        .setChannelMask(android.media.AudioFormat.CHANNEL_OUT_MONO)
                        .setEncoding(android.media.AudioFormat.ENCODING_PCM_16BIT).build())
                .setBufferSizeInBytes(clip.length * 2)
                .setTransferMode(android.media.AudioTrack.MODE_STATIC).build();
        String loaded = track.getState() == android.media.AudioTrack.STATE_NO_STATIC_DATA ? "no-data" : "state" + track.getState();
        int written = track.write(clip, 0, clip.length);
        String ready = track.getState() == android.media.AudioTrack.STATE_INITIALIZED ? "initialized" : "state" + track.getState();
        Positions positions = new Positions();
        track.setPlaybackPositionUpdateListener(positions, main);
        track.setNotificationMarkerPosition(STATIC_FRAMES);
        track.play();
        boolean reached = positions.marker.await(10, java.util.concurrent.TimeUnit.SECONDS);
        int position = track.getPlaybackHeadPosition();
        track.stop();
        track.release();
        return "static=" + loaded + "/" + ready + " static-written=" + written + " static-marker=" + (reached ? positions.markerAt : -1)
                + " static-position=" + position + " static-sha256=" + sha256(clip);
    }

    static void write(java.io.File directory, String result) {
        try (java.io.FileOutputStream out = new java.io.FileOutputStream(new java.io.File(directory, "audio.txt"))) {
            out.write(result.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (java.io.IOException e) {
            // Recorded only when the app can write its own files.
        }
    }
}
