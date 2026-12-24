package com.androdos.resourcefixture;

import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.media.MediaDataSource;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.media.SoundPool;
import android.os.Handler;
import android.os.HandlerThread;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileDescriptor;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

// Compressed audio as an app decodes it (art/framework/MEDIA-HOST.md,
// milestone 2): android.media.MediaExtractor and MediaCodec over the test
// sounds of assets/media (art/framework/media-fixture.lock.json), the decoders
// MediaCodecList reports, and one decoded stream played through AudioTrack.
// Each decode writes the SHA-256 of its PCM; the Windows test requires it to
// equal the PCM the same original decoders give on Linux. Last, SoundPool
// loads one sound from a file descriptor (decoded natively through
// AMediaExtractor/AMediaCodec) and plays it: the host audio server's hash of
// what it received is checked against the same reference PCM.
final class MediaProbe {
    static final String[] FILES = {
        "tone-aac.m4a", "tone-mp3.mp3", "tone-opus.ogg", "tone-vorbis.ogg", "tone-flac.mp4", "tone-flac.flac", "tone-pcm.wav",
    };
    static final long TIMEOUT_US = 10000;

    private MediaProbe() {}

    static final class Result {
        String line;
        byte[] pcm;
        int rate;
        int channels;
    }

    static final class BytesSource extends MediaDataSource {
        private final byte[] data;
        BytesSource(byte[] data) { this.data = data; }
        @Override public int readAt(long position, byte[] buffer, int offset, int size) {
            if (position >= data.length) return -1;
            int count = (int) Math.min(size, data.length - position);
            System.arraycopy(data, (int) position, buffer, offset, count);
            return count;
        }
        @Override public long getSize() { return data.length; }
        @Override public void close() {}
    }

    /** The activity is closing: the audio, media and video checks stop where they are. */
    static volatile boolean ending;

    static String hex(byte[] digest) {
        StringBuilder out = new StringBuilder();
        for (byte b : digest) out.append(String.format("%02x", b & 0xff));
        return out.toString();
    }

    static byte[] readAsset(android.content.Context context, String name) throws Exception {
        try (InputStream in = context.getAssets().open(name)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[16384];
            for (int n; (n = in.read(buffer)) > 0;) out.write(buffer, 0, n);
            return out.toByteArray();
        }
    }

    static int audioTrack(MediaExtractor extractor) {
        for (int i = 0; i < extractor.getTrackCount(); i++) {
            String mime = extractor.getTrackFormat(i).getString(MediaFormat.KEY_MIME);
            if (mime != null && mime.startsWith("audio/")) return i;
        }
        return -1;
    }

    static String describe(String label, MediaFormat input, MediaCodec codec, MediaFormat output, byte[] pcm) throws Exception {
        int rate = output != null && output.containsKey(MediaFormat.KEY_SAMPLE_RATE) ? output.getInteger(MediaFormat.KEY_SAMPLE_RATE) : 0;
        int channels = output != null && output.containsKey(MediaFormat.KEY_CHANNEL_COUNT) ? output.getInteger(MediaFormat.KEY_CHANNEL_COUNT) : 0;
        int encoding = output != null && output.containsKey(MediaFormat.KEY_PCM_ENCODING)
                ? output.getInteger(MediaFormat.KEY_PCM_ENCODING) : AudioFormat.ENCODING_PCM_16BIT;
        return "file=" + label + " mime=" + input.getString(MediaFormat.KEY_MIME) + " codec=" + codec.getName()
                + " rate=" + rate + " channels=" + channels + " encoding=" + encoding + " bytes=" + pcm.length
                + " sha256=" + hex(MessageDigest.getInstance("SHA-256").digest(pcm));
    }

    /** Synchronous decode: dequeue/queue input, dequeue/release output. */
    static Result decodeSync(String label, MediaExtractor extractor) throws Exception {
        int track = audioTrack(extractor);
        if (track < 0) throw new IllegalStateException("no audio track in " + label);
        MediaFormat input = extractor.getTrackFormat(track);
        extractor.selectTrack(track);
        MediaCodec codec = MediaCodec.createDecoderByType(input.getString(MediaFormat.KEY_MIME));
        ByteArrayOutputStream pcm = new ByteArrayOutputStream();
        MediaFormat output = null;
        try {
            codec.configure(input, null, null, 0);
            codec.start();
            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            boolean inputDone = false, outputDone = false;
            long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(30);
            while (!outputDone) {
                if (ending) throw new InterruptedException();
                if (System.nanoTime() > deadline) throw new IllegalStateException("decode timed out: " + label);
                if (!inputDone) {
                    int index = codec.dequeueInputBuffer(TIMEOUT_US);
                    if (index >= 0) {
                        ByteBuffer buffer = codec.getInputBuffer(index);
                        int size = extractor.readSampleData(buffer, 0);
                        if (size < 0) {
                            codec.queueInputBuffer(index, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
                            inputDone = true;
                        } else {
                            codec.queueInputBuffer(index, 0, size, extractor.getSampleTime(), 0);
                            extractor.advance();
                        }
                    }
                }
                int index = codec.dequeueOutputBuffer(info, TIMEOUT_US);
                if (index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    output = codec.getOutputFormat();
                } else if (index >= 0) {
                    ByteBuffer buffer = codec.getOutputBuffer(index);
                    byte[] bytes = new byte[info.size];
                    buffer.position(info.offset);
                    buffer.get(bytes);
                    pcm.write(bytes);
                    codec.releaseOutputBuffer(index, false);
                    if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) outputDone = true;
                }
            }
            codec.stop();
            Result result = new Result();
            result.pcm = pcm.toByteArray();
            result.line = describe(label, input, codec, output, result.pcm);
            result.rate = output.getInteger(MediaFormat.KEY_SAMPLE_RATE);
            result.channels = output.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
            return result;
        } finally {
            codec.release();
            extractor.release();
        }
    }

    /** Asynchronous decode: MediaCodec.Callback on its own looper. */
    static Result decodeAsync(String label, final MediaExtractor extractor) throws Exception {
        int track = audioTrack(extractor);
        if (track < 0) throw new IllegalStateException("no audio track in " + label);
        final MediaFormat input = extractor.getTrackFormat(track);
        extractor.selectTrack(track);
        final MediaCodec codec = MediaCodec.createDecoderByType(input.getString(MediaFormat.KEY_MIME));
        final ByteArrayOutputStream pcm = new ByteArrayOutputStream();
        final MediaFormat[] output = new MediaFormat[1];
        final Throwable[] failure = new Throwable[1];
        final CountDownLatch done = new CountDownLatch(1);
        HandlerThread thread = new HandlerThread("media-probe-codec");
        thread.start();
        try {
            codec.setCallback(new MediaCodec.Callback() {
                boolean inputDone;
                @Override public void onInputBufferAvailable(MediaCodec c, int index) {
                    if (inputDone) return;
                    ByteBuffer buffer = c.getInputBuffer(index);
                    int size = extractor.readSampleData(buffer, 0);
                    if (size < 0) {
                        c.queueInputBuffer(index, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
                        inputDone = true;
                    } else {
                        c.queueInputBuffer(index, 0, size, extractor.getSampleTime(), 0);
                        extractor.advance();
                    }
                }
                @Override public void onOutputBufferAvailable(MediaCodec c, int index, MediaCodec.BufferInfo info) {
                    ByteBuffer buffer = c.getOutputBuffer(index);
                    byte[] bytes = new byte[info.size];
                    buffer.position(info.offset);
                    buffer.get(bytes);
                    pcm.write(bytes, 0, bytes.length);
                    c.releaseOutputBuffer(index, false);
                    if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) done.countDown();
                }
                @Override public void onError(MediaCodec c, MediaCodec.CodecException e) {
                    failure[0] = e;
                    done.countDown();
                }
                @Override public void onOutputFormatChanged(MediaCodec c, MediaFormat format) { output[0] = format; }
            }, new Handler(thread.getLooper()));
            codec.configure(input, null, null, 0);
            codec.start();
            if (!done.await(30, TimeUnit.SECONDS)) throw new IllegalStateException("decode timed out: " + label);
            if (failure[0] != null) throw new IllegalStateException("codec error: " + failure[0]);
            codec.stop();
            Result result = new Result();
            result.pcm = pcm.toByteArray();
            result.line = describe(label, input, codec, output[0], result.pcm);
            return result;
        } finally {
            codec.release();
            extractor.release();
            thread.quitSafely();
        }
    }

    static String codecList() {
        List<String> names = new ArrayList<>();
        for (MediaCodecInfo info : new MediaCodecList(MediaCodecList.ALL_CODECS).getCodecInfos()) {
            StringBuilder entry = new StringBuilder(info.getName());
            for (String type : info.getSupportedTypes()) {
                entry.append(':').append(type);
                MediaCodecInfo.AudioCapabilities audio = info.getCapabilitiesForType(type).getAudioCapabilities();
                if (audio != null) entry.append('/').append(audio.getMaxInputChannelCount());
            }
            if (info.isEncoder()) entry.append(":encoder");
            if (info.isSoftwareOnly()) entry.append(":software");
            names.add(entry.toString());
        }
        return "codecs=" + String.join(",", names);
    }

    /** Plays PCM through a streaming AudioTrack; returns the frames written. */
    static int play(byte[] pcm, int rate, int channels) {
        int mask = channels == 1 ? AudioFormat.CHANNEL_OUT_MONO : AudioFormat.CHANNEL_OUT_STEREO;
        AudioTrack track = new AudioTrack.Builder()
                .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
                .setAudioFormat(new AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .setSampleRate(rate).setChannelMask(mask).build())
                .setTransferMode(AudioTrack.MODE_STREAM)
                .setBufferSizeInBytes(AudioTrack.getMinBufferSize(rate, mask, AudioFormat.ENCODING_PCM_16BIT) * 2)
                .build();
        try {
            track.play();
            int written = 0;
            // A tenth of a second at a time, so that the check can end.
            final int part = Math.max(1, rate / 10) * 2 * channels;
            while (written < pcm.length && !ending) {
                int n = track.write(pcm, written, Math.min(part, pcm.length - written));
                if (n <= 0) break;
                written += n;
            }
            // Let the track play out what was written before stopping and
            // releasing it (release ends playback at once): the audio server
            // must receive every frame.
            final int frames = written / (2 * channels);
            final long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(10);
            while (track.getPlaybackHeadPosition() < frames && !ending && System.nanoTime() < deadline) {
                try { Thread.sleep(20); } catch (InterruptedException e) { break; }
            }
            track.stop();
            return frames;
        } finally {
            track.release();
        }
    }

    /**
     * SoundPool: load a sound through a file descriptor, wait for its
     * OnLoadComplete, play it once and let it play out, then release the pool
     * (which releases its AudioTrack: the audio server logs the samples it
     * received).
     */
    static String soundPool(android.content.Context context, String name) throws Exception {
        File copy = new File(context.getFilesDir(), "media-sound-" + name);
        try (FileOutputStream file = new FileOutputStream(copy)) { file.write(readAsset(context, "media/" + name)); }
        final SoundPool pool = new SoundPool.Builder().setMaxStreams(1)
                .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                        .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build())
                .build();
        HandlerThread thread = new HandlerThread("media-probe-soundpool");
        thread.start();
        try {
            // The listener is bound to the looper of the thread that sets it.
            final CountDownLatch loaded = new CountDownLatch(1);
            final int[] completion = {0, -1};
            final CountDownLatch listening = new CountDownLatch(1);
            new Handler(thread.getLooper()).post(new Runnable() {
                @Override public void run() {
                    pool.setOnLoadCompleteListener(new SoundPool.OnLoadCompleteListener() {
                        @Override public void onLoadComplete(SoundPool soundPool, int sampleId, int status) {
                            completion[0] = sampleId;
                            completion[1] = status;
                            loaded.countDown();
                        }
                    });
                    listening.countDown();
                }
            });
            if (!listening.await(10, TimeUnit.SECONDS)) throw new IllegalStateException("SoundPool listener not set");
            int sample;
            try (FileInputStream file = new FileInputStream(copy)) {
                sample = pool.load(file.getFD(), 0, copy.length(), 1);
            }
            if (sample <= 0) throw new IllegalStateException("SoundPool.load failed");
            if (!loaded.await(30, TimeUnit.SECONDS)) throw new IllegalStateException("SoundPool load timed out");
            if (completion[0] != sample || completion[1] != 0) {
                throw new IllegalStateException("SoundPool load completed sample=" + completion[0] + " status=" + completion[1]);
            }
            int stream = pool.play(sample, 1f, 1f, 1, 0, 1f);
            if (stream == 0) throw new IllegalStateException("SoundPool.play failed");
            Thread.sleep(2500);   // the one-second sound plays out
            return "soundpool=" + name + " sample=" + sample + " status=" + completion[1] + " stream=" + stream;
        } finally {
            pool.release();
            thread.quitSafely();
            copy.delete();
        }
    }

    static String run(android.content.Context context) throws Exception {
        StringBuilder out = new StringBuilder();
        out.append(codecList()).append('\n');
        Result played = null;
        for (String name : FILES) {
            MediaExtractor extractor = new MediaExtractor();
            extractor.setDataSource(new BytesSource(readAsset(context, "media/" + name)));
            Result result = decodeSync(name, extractor);
            out.append(result.line).append('\n');
            if (name.equals("tone-aac.m4a")) played = result;
        }
        // The same sound through a file descriptor (setDataSource(FileDescriptor):
        // the extractor reads the app's descriptor) and an asynchronous codec.
        File copy = new File(context.getFilesDir(), "media-copy.m4a");
        try (FileOutputStream file = new FileOutputStream(copy)) { file.write(readAsset(context, "media/tone-aac.m4a")); }
        try (FileInputStream file = new FileInputStream(copy)) {
            MediaExtractor extractor = new MediaExtractor();
            FileDescriptor fd = file.getFD();
            extractor.setDataSource(fd, 0, copy.length());
            out.append(decodeAsync("fd-async:tone-aac.m4a", extractor).line).append('\n');
        }
        copy.delete();
        out.append("played=tone-aac.m4a frames=").append(play(played.pcm, played.rate, played.channels))
                .append(" rate=").append(played.rate).append(" channels=").append(played.channels).append('\n');
        out.append(soundPool(context, "tone-vorbis.ogg")).append('\n');
        return out.toString();
    }

    static void write(File directory, String result) {
        try (FileOutputStream out = new FileOutputStream(new File(directory, "media.txt"))) {
            out.write(result.getBytes("UTF-8"));
        } catch (Exception ignored) {
        }
    }
}
