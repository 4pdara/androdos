// SPDX-License-Identifier: Apache-2.0
package com.androdos.recorderfixture;

import android.graphics.ImageFormat;
import android.graphics.SurfaceTexture;
import android.media.AudioFormat;
import android.media.AudioRecord;
import android.media.AudioTimestamp;
import android.media.CamcorderProfile;
import android.media.EncoderProfiles;
import android.media.Image;
import android.media.ImageReader;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.media.MediaFormat;
import android.media.MediaMuxer;
import android.media.MediaRecorder;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.view.Surface;

import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.Semaphore;
import java.util.concurrent.TimeUnit;

/** MediaCodec's encoders with a MediaMuxer, as CameraX and video editors use them. */
final class Encoders {
    private static final String AVC = MediaFormat.MIMETYPE_VIDEO_AVC;
    private static final String AAC = MediaFormat.MIMETYPE_AUDIO_AAC;
    private static final int RATE = 48000;
    private static final int WIDTH = 320;  // of buffers()
    private static final int HEIGHT = 240;
    private static final int LEFT_OUT = 45;  // the picture from which kept.mp4 misses ten
    private final RecorderActivity activity;
    private String encoder;  // for H.264

    Encoders(RecorderActivity activity) {
        this.activity = activity;
    }

    boolean pictures() {
        return encoder != null;
    }

    /** What the lists and the profiles say agrees with each other. */
    void listed() {
        activity.check("listed", new RecorderActivity.Check() {
            @Override public String run() {
                List<String> encoders = new ArrayList<>();
                for (MediaCodecInfo info : new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos()) {
                    for (String type : info.getSupportedTypes()) {
                        if (info.isEncoder()) {
                            encoders.add(type);
                        }
                    }
                }
                activity.record("encoders", encoders.toString());
                encoder = new MediaCodecList(MediaCodecList.REGULAR_CODECS).findEncoderForFormat(MediaFormat.createVideoFormat(AVC, 1280, 720));
                boolean camera = activity.getPackageManager().hasSystemFeature("android.hardware.camera.any");
                StringBuilder profiles = new StringBuilder();
                for (int quality = 0; quality <= 13; quality++) {
                    if (!CamcorderProfile.hasProfile(0, quality)) {
                        continue;
                    }
                    CamcorderProfile profile = CamcorderProfile.get(0, quality);
                    EncoderProfiles all = CamcorderProfile.getAll("0", quality);
                    EncoderProfiles.VideoProfile video = all.getVideoProfiles().get(0);
                    if (video.getWidth() != profile.videoFrameWidth || video.getHeight() != profile.videoFrameHeight || !AVC.equals(video.getMediaType())
                            || !AAC.equals(all.getAudioProfiles().get(0).getMediaType())) {
                        return "profile " + quality + ": " + video.getMediaType() + " " + video.getWidth() + "x" + video.getHeight();
                    }
                    MediaFormat format = MediaFormat.createVideoFormat(AVC, profile.videoFrameWidth, profile.videoFrameHeight);
                    format.setInteger(MediaFormat.KEY_BIT_RATE, profile.videoBitRate);
                    format.setInteger(MediaFormat.KEY_FRAME_RATE, profile.videoFrameRate);
                    if (new MediaCodecList(MediaCodecList.REGULAR_CODECS).findEncoderForFormat(format) == null) {
                        return "profile " + quality + " without an encoder: " + format;
                    }
                    profiles.append(profiles.length() == 0 ? "" : ",").append(quality);
                }
                activity.record("profiles", profiles.toString());
                boolean expected = camera && encoder != null;
                return expected == (profiles.length() != 0) && encoders.contains(AVC) == (encoder != null) && encoders.contains(AAC) ? null
                        : "encoder " + encoder + " camera " + camera + " profiles " + profiles + " encoders " + encoders;
            }
        });
    }

    void run() {
        activity.check("drawn", new RecorderActivity.Check() {
            @Override public String run() throws Exception {
                return drawn("drawn.mp4", false);
            }
        });
        activity.check("kept", new RecorderActivity.Check() {
            @Override public String run() throws Exception {
                return drawn("kept.mp4", true);
            }
        });
        activity.check("buffers", new RecorderActivity.Check() {
            @Override public String run() throws Exception {
                return buffers();
            }
        });
    }

    /** A muxer that starts once every track is known; what comes before waits. */
    private static final class Movie {
        private final MediaMuxer muxer;
        private final int tracks;
        private int known;
        private final List<Object[]> waiting = new ArrayList<>();

        Movie(String path, int tracks) throws Exception {
            muxer = new MediaMuxer(path, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4);
            this.tracks = tracks;
        }

        synchronized int track(MediaFormat format) {
            int track = muxer.addTrack(format);
            if (++known == tracks) {
                muxer.start();
                for (Object[] sample : waiting) {
                    muxer.writeSampleData((Integer) sample[0], (ByteBuffer) sample[1], (MediaCodec.BufferInfo) sample[2]);
                }
                waiting.clear();
            }
            return track;
        }

        synchronized void write(int track, ByteBuffer data, MediaCodec.BufferInfo info) {
            if (known == tracks) {
                muxer.writeSampleData(track, data, info);
                return;
            }
            ByteBuffer copy = ByteBuffer.allocate(info.size);
            data.position(info.offset).limit(info.offset + info.size);
            copy.put(data).flip();
            MediaCodec.BufferInfo same = new MediaCodec.BufferInfo();
            same.set(0, info.size, info.presentationTimeUs, info.flags);
            waiting.add(new Object[] {track, copy, same});
        }

        void finish() {
            muxer.stop();
            muxer.release();
        }
    }

    /** What an encoder made until now, or all of it. */
    private static final class Output {
        private final MediaCodec codec;
        private final Movie movie;
        private int track = -1;
        int samples;

        Output(MediaCodec codec, Movie movie) {
            this.codec = codec;
            this.movie = movie;
        }

        boolean take(boolean all) {
            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            for (long end = System.nanoTime() + 20000000000L;;) {
                int index = codec.dequeueOutputBuffer(info, all ? 10000 : 0);
                if (index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    track = movie.track(codec.getOutputFormat());
                } else if (index >= 0) {
                    if (info.size > 0 && (info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) == 0) {
                        movie.write(track, codec.getOutputBuffer(index), info);
                        samples++;
                    }
                    codec.releaseOutputBuffer(index, false);
                    if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                        return true;
                    }
                } else if (!all || System.nanoTime() > end) {
                    return false;
                }
            }
        }
    }

    private MediaCodec pictureEncoder(int color, int width, int height) throws Exception {
        MediaFormat format = MediaFormat.createVideoFormat(AVC, width, height);
        format.setInteger(MediaFormat.KEY_COLOR_FORMAT, color);
        format.setInteger(MediaFormat.KEY_BIT_RATE, 2000000);
        format.setInteger(MediaFormat.KEY_FRAME_RATE, 30);
        format.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1);
        MediaCodec codec = MediaCodec.createByCodecName(encoder);
        codec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
        return codec;
    }

    /**
     * The camera's pictures drawn with OpenGL ES to the encoder's Surface, and
     * the microphone. kept: to a Surface of the app's own that the encoder is
     * given, with a moment in which the encoder takes no picture, as CameraX.
     */
    private String drawn(String file, boolean kept) throws Exception {
        Movie movie = new Movie(activity.movie(file).getPath(), 2);
        MediaCodec codec = pictureEncoder(MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface, 640, 480);
        Surface input = kept ? MediaCodec.createPersistentInputSurface() : codec.createInputSurface();
        if (kept) {
            codec.setInputSurface(input);
        }
        codec.start();
        Sound sound = new Sound(movie);
        HandlerThread frames = new HandlerThread("frames");
        frames.start();
        final Semaphore arrived = new Semaphore(0);
        Output output = new Output(codec, movie);
        int drawn = 0;
        try (Painter painter = new Painter(input)) {
            SurfaceTexture texture = painter.texture();
            texture.setDefaultBufferSize(640, 480);
            texture.setOnFrameAvailableListener(new SurfaceTexture.OnFrameAvailableListener() {
                @Override public void onFrameAvailable(SurfaceTexture from) {
                    arrived.release();
                }
            }, new Handler(frames.getLooper()));
            Surface camera = new Surface(texture);
            try (Eye eye = new Eye(activity, camera)) {
                sound.start();
                for (long end = System.nanoTime() + 4000000000L; System.nanoTime() < end;) {
                    if (!arrived.tryAcquire(20, TimeUnit.SECONDS)) {
                        return "no picture after " + drawn;
                    }
                    if (kept && (drawn == LEFT_OUT || drawn == LEFT_OUT + 10)) {
                        Bundle change = new Bundle();
                        change.putInt(MediaCodec.PARAMETER_KEY_SUSPEND, drawn == LEFT_OUT ? 1 : 0);
                        change.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0);
                        codec.setParameters(change);
                    }
                    drawn += painter.draw() ? 1 : 0;
                    output.take(false);
                }
            }
            camera.release();
        } finally {
            sound.done = true;
            frames.quitSafely();
        }
        codec.signalEndOfInputStream();
        boolean ended = output.take(true);
        sound.join();
        codec.release();
        input.release();
        movie.finish();
        if (sound.wrong != null) {
            throw new IllegalStateException(sound.wrong);
        }
        int expected = kept ? drawn - 10 : drawn;
        return ended && Math.abs(output.samples - expected) <= 2 ? null : "ended " + ended + ", drawn " + drawn + ", encoded " + output.samples;
    }

    /** AudioRecord through the AAC encoder, timed by the recorder's own timestamps. */
    private static final class Sound extends Thread {
        private final Movie movie;
        volatile boolean done;
        volatile Throwable wrong;

        Sound(Movie movie) {
            this.movie = movie;
        }

        @Override
        public void run() {
            try {
                record();
            } catch (Throwable e) {
                wrong = e;
            }
        }

        @SuppressWarnings("MissingPermission")
        private void record() throws Exception {
            MediaFormat format = MediaFormat.createAudioFormat(AAC, RATE, 1);
            format.setInteger(MediaFormat.KEY_AAC_PROFILE, MediaCodecInfo.CodecProfileLevel.AACObjectLC);
            format.setInteger(MediaFormat.KEY_BIT_RATE, 128000);
            MediaCodec codec = MediaCodec.createEncoderByType(AAC);
            codec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
            codec.start();
            AudioRecord record = new AudioRecord(MediaRecorder.AudioSource.CAMCORDER, RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, RATE);
            Output output = new Output(codec, movie);
            record.startRecording();
            AudioTimestamp time = new AudioTimestamp();
            long frames = 0;
            boolean ended = false;
            for (boolean last = false; !last;) {
                int index = codec.dequeueInputBuffer(10000);
                if (index >= 0) {
                    ByteBuffer buffer = codec.getInputBuffer(index);
                    int bytes = record.read(buffer, Math.min(buffer.capacity(), 2048));
                    if (bytes <= 0 || record.getTimestamp(time, AudioTimestamp.TIMEBASE_MONOTONIC) != AudioRecord.SUCCESS) {
                        throw new IllegalStateException("read " + bytes);
                    }
                    last = done;
                    long at = time.nanoTime - (time.framePosition - frames) * 1000000000L / RATE;
                    codec.queueInputBuffer(index, 0, bytes, at / 1000, last ? MediaCodec.BUFFER_FLAG_END_OF_STREAM : 0);
                    frames += bytes / 2;
                }
                ended = output.take(false);
            }
            record.stop();
            record.release();
            if (!ended && !output.take(true)) {
                throw new IllegalStateException("the AAC encoder did not end");
            }
            codec.release();
        }
    }

    /** Pictures of an ImageReader copied to the encoder's own input images. */
    private String buffers() throws Exception {
        Movie movie = new Movie(activity.movie("buffers.mp4").getPath(), 1);
        MediaCodec codec = pictureEncoder(MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible, WIDTH, HEIGHT);
        codec.start();
        Output output = new Output(codec, movie);
        int given = 0;
        try (ImageReader reader = ImageReader.newInstance(WIDTH, HEIGHT, ImageFormat.YUV_420_888, 4); Eye eye = new Eye(activity, reader.getSurface())) {
            for (long end = System.nanoTime() + 2500000000L; System.nanoTime() < end;) {
                output.take(false);
                Image image = reader.acquireNextImage();
                int index = image == null ? -1 : codec.dequeueInputBuffer(1000000);
                if (index < 0) {
                    if (image != null) {
                        image.close();
                        return "no input buffer after " + given;
                    }
                    Thread.sleep(3);
                    continue;
                }
                copy(image, codec.getInputImage(index));
                codec.queueInputBuffer(index, 0, WIDTH * HEIGHT * 3 / 2, image.getTimestamp() / 1000, 0);
                image.close();
                given++;
            }
        }
        int index = codec.dequeueInputBuffer(5000000);
        codec.queueInputBuffer(index, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
        boolean ended = output.take(true);
        codec.stop();
        codec.release();
        movie.finish();
        return ended && output.samples == given ? null : "ended " + ended + ", given " + given + ", encoded " + output.samples;
    }

    private static void copy(Image from, Image to) {
        for (int p = 0; p < 3; p++) {
            Image.Plane source = from.getPlanes()[p];
            Image.Plane target = to.getPlanes()[p];
            int width = p == 0 ? WIDTH : WIDTH / 2;
            int height = p == 0 ? HEIGHT : HEIGHT / 2;
            byte[] row = new byte[width * source.getPixelStride()];
            byte[] line = new byte[width * target.getPixelStride()];
            ByteBuffer in = source.getBuffer();
            ByteBuffer out = target.getBuffer();
            for (int y = 0; y < height; y++) {
                in.position(y * source.getRowStride());
                in.get(row, 0, Math.min(row.length, in.remaining()));
                int at = y * target.getRowStride();
                int length = Math.min(line.length, out.capacity() - at);
                if (target.getPixelStride() > 1) {  // the other plane's bytes stay
                    out.position(at);
                    out.get(line, 0, length);
                }
                for (int x = 0; x < width; x++) {
                    line[x * target.getPixelStride()] = row[x * source.getPixelStride()];
                }
                out.position(at);
                out.put(line, 0, length);
            }
        }
    }
}
