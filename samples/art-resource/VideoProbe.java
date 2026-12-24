package com.androdos.resourcefixture;

import android.content.Context;
import android.media.Image;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.media.MediaMuxer;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;

// Video as an app decodes and remuxes it (art/framework/MEDIA-HOST.md,
// milestone 3): the video decoders MediaCodecList reports, and every clip of
// assets/video (art/framework/media-video-fixture.lock.json) through
// MediaExtractor and a MediaCodec with byte-buffer output. For each clip it
// writes the SHA-256 of what the client buffers held, of the pictures read
// through Image planes (the same bytes FFmpeg's own decoders give, which the
// Linux reference build checks), and of the presentation times; the Windows
// test requires each to equal the Linux reference. Then MediaMuxer remuxes
// the AVC clip (video and sound) to MP4 and the VP9 clip to WebM; their
// samples are read back with MediaExtractor and compared with the original's,
// and the remuxed AVC is decoded again.
final class VideoProbe {
    static final String[] CLIPS = {"clip-avc.mp4", "clip-vp8.webm", "clip-vp9.webm", "clip-av1.mp4"};
    static final long TIMEOUT_US = 10000;

    private VideoProbe() {}

    static String hex(byte[] digest) {
        StringBuilder out = new StringBuilder();
        for (byte b : digest) out.append(String.format("%02x", b & 0xff));
        return out.toString();
    }

    static File copyAsset(Context context, String name) throws Exception {
        File copy = new File(context.getFilesDir(), "video-" + name);
        try (FileOutputStream file = new FileOutputStream(copy)) { file.write(MediaProbe.readAsset(context, "video/" + name)); }
        return copy;
    }

    static int track(MediaExtractor extractor, String kind) {
        for (int i = 0; i < extractor.getTrackCount(); i++) {
            String mime = extractor.getTrackFormat(i).getString(MediaFormat.KEY_MIME);
            if (mime != null && mime.startsWith(kind)) return i;
        }
        return -1;
    }

    static String videoCodecs() {
        List<String> names = new ArrayList<>();
        for (MediaCodecInfo info : new MediaCodecList(MediaCodecList.ALL_CODECS).getCodecInfos()) {
            for (String type : info.getSupportedTypes()) {
                if (!type.startsWith("video/")) continue;
                MediaCodecInfo.CodecCapabilities caps = info.getCapabilitiesForType(type);
                MediaCodecInfo.VideoCapabilities video = caps.getVideoCapabilities();
                boolean flexible = false;
                for (int format : caps.colorFormats) flexible |= format == MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible;
                names.add(info.getName() + ":" + type + "/" + video.getSupportedWidths().getUpper() + "x" + video.getSupportedHeights().getUpper()
                        + ":320x240=" + video.isSizeSupported(320, 240) + ":profiles=" + caps.profileLevels.length
                        + ":flexible=" + flexible + (info.isEncoder() ? ":encoder" : "") + (info.isSoftwareOnly() ? ":software" : ""));
            }
        }
        return "video-codecs=" + String.join(",", names);
    }

    /** The picture of an Image as compact planes: Y, then U, then V, each at its own size. */
    static byte[] planes(Image image) {
        int width = image.getCropRect().width(), height = image.getCropRect().height();
        ByteArrayOutputStream out = new ByteArrayOutputStream(width * height * 3 / 2);
        Image.Plane[] planes = image.getPlanes();
        for (int p = 0; p < planes.length; p++) {
            int w = p == 0 ? width : (width + 1) / 2, h = p == 0 ? height : (height + 1) / 2;
            ByteBuffer buffer = planes[p].getBuffer();
            int row = planes[p].getRowStride(), pixel = planes[p].getPixelStride();
            byte[] line = new byte[w];
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) line[x] = buffer.get(y * row + x * pixel);
                out.write(line, 0, w);
            }
        }
        return out.toByteArray();
    }

    /** Decodes the video track of a file with byte-buffer output, synchronously. */
    static String decode(String label, File file) throws Exception {
        MediaExtractor extractor = new MediaExtractor();
        try (FileInputStream in = new FileInputStream(file)) {
            extractor.setDataSource(in.getFD(), 0, file.length());
        }
        int index = track(extractor, "video/");
        if (index < 0) throw new IllegalStateException("no video track in " + label);
        MediaFormat input = extractor.getTrackFormat(index);
        extractor.selectTrack(index);
        MediaCodec codec = MediaCodec.createDecoderByType(input.getString(MediaFormat.KEY_MIME));
        MessageDigest buffers = MessageDigest.getInstance("SHA-256"), pictures = MessageDigest.getInstance("SHA-256"),
                times = MessageDigest.getInstance("SHA-256");
        long bufferBytes = 0, imageBytes = 0, firstUs = -1, lastUs = -1;
        int frames = 0, width = 0, height = 0;
        boolean ordered = true;
        MediaFormat output = null;
        try {
            codec.configure(input, null, null, 0);
            codec.start();
            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            boolean inputDone = false, outputDone = false;
            long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(60);
            while (!outputDone) {
                if (MediaProbe.ending) throw new InterruptedException();
                if (System.nanoTime() > deadline) throw new IllegalStateException("decode timed out: " + label);
                if (!inputDone) {
                    int in = codec.dequeueInputBuffer(TIMEOUT_US);
                    if (in >= 0) {
                        ByteBuffer buffer = codec.getInputBuffer(in);
                        int size = extractor.readSampleData(buffer, 0);
                        if (size < 0) {
                            codec.queueInputBuffer(in, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
                            inputDone = true;
                        } else {
                            codec.queueInputBuffer(in, 0, size, extractor.getSampleTime(), 0);
                            extractor.advance();
                        }
                    }
                }
                int out = codec.dequeueOutputBuffer(info, TIMEOUT_US);
                if (out == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    output = codec.getOutputFormat();
                } else if (out >= 0) {
                    if (info.size > 0) {
                        // The picture through its Image, then the buffer's bytes.
                        try (Image image = codec.getOutputImage(out)) {
                            if (image == null) {
                                throw new IllegalStateException("no Image for output " + out + " of " + label + ": offset=" + info.offset
                                        + " size=" + info.size + " format=" + codec.getOutputFormat(out));
                            }
                            byte[] compact = planes(image);
                            pictures.update(compact);
                            imageBytes += compact.length;
                            width = image.getCropRect().width();
                            height = image.getCropRect().height();
                        }
                        ByteBuffer buffer = codec.getOutputBuffer(out);
                        byte[] bytes = new byte[info.size];
                        buffer.position(info.offset);
                        buffer.get(bytes);
                        buffers.update(bytes);
                        bufferBytes += bytes.length;
                        times.update((info.presentationTimeUs + "\n").getBytes("UTF-8"));
                        if (lastUs >= 0 && info.presentationTimeUs <= lastUs) ordered = false;
                        if (firstUs < 0) firstUs = info.presentationTimeUs;
                        lastUs = info.presentationTimeUs;
                        frames++;
                    }
                    codec.releaseOutputBuffer(out, false);
                    if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) outputDone = true;
                }
            }
            codec.stop();
            String format = output == null ? "none" : output.getString(MediaFormat.KEY_MIME) + "/"
                    + output.getInteger(MediaFormat.KEY_COLOR_FORMAT) + "/" + output.getInteger(MediaFormat.KEY_WIDTH) + "x"
                    + output.getInteger(MediaFormat.KEY_HEIGHT) + "/stride=" + output.getInteger(MediaFormat.KEY_STRIDE)
                    + "/crop=" + output.getInteger("crop-left") + "," + output.getInteger("crop-top") + ","
                    + output.getInteger("crop-right") + "," + output.getInteger("crop-bottom");
            return "video=" + label + " mime=" + input.getString(MediaFormat.KEY_MIME) + " codec=" + codec.getName()
                    + " width=" + width + " height=" + height + " frames=" + frames + " first_us=" + firstUs + " last_us=" + lastUs
                    + " ordered=" + (ordered ? 1 : 0) + " buffer_bytes=" + bufferBytes + " buffer_sha256=" + hex(buffers.digest())
                    + " image_bytes=" + imageBytes + " image_sha256=" + hex(pictures.digest())
                    + " times_sha256=" + hex(times.digest()) + " format=" + format;
        } finally {
            codec.release();
            extractor.release();
        }
    }

    /**
     * Every sample of every track, track by track: the samples' data ("MIME
     * SYNC SIZE\n" and the bytes) and times ("MIME TIME\n") hashed apart, as
     * media-codec-reference --remux reads them (reference.cpp).
     */
    static final class Samples {
        String kinds = "";
        String data;
        String times;
        List<Long> timesUs = new ArrayList<>();
        int tracks;
    }

    static Samples samples(File file) throws Exception {
        Samples out = new Samples();
        MediaExtractor extractor = new MediaExtractor();
        try (FileInputStream in = new FileInputStream(file)) { extractor.setDataSource(in.getFD(), 0, file.length()); }
        MessageDigest data = MessageDigest.getInstance("SHA-256"), times = MessageDigest.getInstance("SHA-256");
        out.tracks = extractor.getTrackCount();
        ByteBuffer buffer = ByteBuffer.allocate(4 << 20);
        for (int t = 0; t < extractor.getTrackCount(); t++) {
            String mime = extractor.getTrackFormat(t).getString(MediaFormat.KEY_MIME);
            out.kinds += (t > 0 ? "+" : "") + mime;
            for (int i = 0; i < extractor.getTrackCount(); i++) extractor.unselectTrack(i);
            extractor.selectTrack(t);
            extractor.seekTo(0, MediaExtractor.SEEK_TO_PREVIOUS_SYNC);
            for (;;) {
                int size = extractor.readSampleData(buffer, 0);
                if (size < 0) break;
                byte[] bytes = new byte[size];
                buffer.position(0);
                buffer.get(bytes);
                int sync = (extractor.getSampleFlags() & MediaExtractor.SAMPLE_FLAG_SYNC) != 0 ? 1 : 0;
                data.update((mime + " " + sync + " " + size + "\n").getBytes("UTF-8"));
                data.update(bytes);
                times.update((mime + " " + extractor.getSampleTime() + "\n").getBytes("UTF-8"));
                out.timesUs.add(extractor.getSampleTime());
                extractor.advance();
            }
        }
        extractor.release();
        out.data = hex(data.digest());
        out.times = hex(times.digest());
        return out;
    }

    /** MediaMuxer: every sample of every track of |source| into a new file of |format|. */
    static String remux(Context context, File source, String label, int format) throws Exception {
        File target = new File(context.getFilesDir(), "remux-" + label);
        target.delete();
        MediaExtractor extractor = new MediaExtractor();
        try (FileInputStream in = new FileInputStream(source)) { extractor.setDataSource(in.getFD(), 0, source.length()); }
        int written = 0;
        try (RandomAccessFile file = new RandomAccessFile(target, "rw")) {
            MediaMuxer muxer = new MediaMuxer(file.getFD(), format);
            int[] map = new int[extractor.getTrackCount()];
            for (int i = 0; i < extractor.getTrackCount(); i++) {
                map[i] = muxer.addTrack(extractor.getTrackFormat(i));
                extractor.selectTrack(i);
            }
            muxer.start();
            ByteBuffer buffer = ByteBuffer.allocate(4 << 20);
            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            for (;;) {
                int size = extractor.readSampleData(buffer, 0);
                if (size < 0) break;
                int flags = (extractor.getSampleFlags() & MediaExtractor.SAMPLE_FLAG_SYNC) != 0 ? MediaCodec.BUFFER_FLAG_KEY_FRAME : 0;
                info.set(0, size, extractor.getSampleTime(), flags);
                muxer.writeSampleData(map[extractor.getSampleTrackIndex()], buffer, info);
                written++;
                extractor.advance();
            }
            muxer.stop();
            muxer.release();
        } finally {
            extractor.release();
        }
        Samples before = samples(source), after = samples(target);
        long delta = before.timesUs.size() == after.timesUs.size() ? 0 : -1;
        for (int i = 0; delta >= 0 && i < before.timesUs.size(); i++) {
            delta = Math.max(delta, Math.abs(before.timesUs.get(i) - after.timesUs.get(i)));
        }
        String line = "remux=" + label + " written=" + written + " stop=0 tracks=" + after.tracks + " samples=" + after.timesUs.size()
                + " same_data=" + (before.kinds.equals(after.kinds) && before.data.equals(after.data) ? 1 : 0)
                + " max_time_delta_us=" + delta + " data=" + after.kinds + ":" + after.data
                + " original_times=" + before.times + " remuxed_times=" + after.times;
        // The remuxed AVC clip decodes to the original's pictures.
        if (label.endsWith(".mp4")) line += "\n" + decode("remux:" + label, target);
        target.delete();
        return line;
    }

    static String run(Context context) throws Exception {
        StringBuilder out = new StringBuilder();
        out.append(videoCodecs()).append('\n');
        List<File> copies = new ArrayList<>();
        try {
            for (String name : CLIPS) {
                File copy = copyAsset(context, name);
                copies.add(copy);
                out.append(decode(name, copy)).append('\n');
            }
            out.append(remux(context, copies.get(0), "avc.mp4", MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)).append('\n');
            out.append(remux(context, copies.get(2), "vp9.webm", MediaMuxer.OutputFormat.MUXER_OUTPUT_WEBM)).append('\n');
        } finally {
            for (File copy : copies) copy.delete();
        }
        return out.toString();
    }

    static void write(File directory, String result) {
        try (FileOutputStream out = new FileOutputStream(new File(directory, "video.txt"))) {
            out.write(result.getBytes("UTF-8"));
        } catch (Exception ignored) {
        }
    }
}
