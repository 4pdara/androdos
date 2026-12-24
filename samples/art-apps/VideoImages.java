// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorSpace;
import android.graphics.ImageFormat;
import android.graphics.Paint;
import android.hardware.HardwareBuffer;
import android.media.Image;
import android.media.ImageReader;
import android.media.MediaCodec;
import android.media.MediaFormat;
import android.os.Handler;
import android.os.HandlerThread;

import java.io.ByteArrayOutputStream;
import java.nio.ByteBuffer;
import java.util.ArrayDeque;
import java.util.Arrays;

/**
 * A video decoder and an ImageReader made without the video's size, as Flutter's video player has them: the pictures come in the
 * size of the video, and the decoder does not go on without end while the player keeps what it has.
 */
final class VideoImages {
    private static final String VP8 = "video/x-vnd.on2.vp8";
    private static final int WIDTH = 96, HEIGHT = 64, FRAMES = 80;
    /** More than Android's own software decoders hand out before one comes back. */
    private static final int MOST = 24;

    private VideoImages() {}

    /** One VP8 key frame, red above and blue below: what a lossy WebP file holds. */
    private static byte[] frame() {
        Bitmap bitmap = Bitmap.createBitmap(WIDTH, HEIGHT, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(bitmap);
        canvas.drawColor(Color.RED);
        Paint paint = new Paint();
        paint.setColor(Color.BLUE);
        canvas.drawRect(0, HEIGHT / 2, WIDTH, HEIGHT, paint);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        bitmap.compress(Bitmap.CompressFormat.WEBP_LOSSY, 90, out);
        byte[] webp = out.toByteArray();
        for (int at = 12; at + 8 < webp.length; ) {
            int size = (webp[at + 4] & 255) | (webp[at + 5] & 255) << 8 | (webp[at + 6] & 255) << 16;
            if (webp[at] == 'V' && webp[at + 1] == 'P' && webp[at + 2] == '8' && webp[at + 3] == ' ') {
                return Arrays.copyOfRange(webp, at + 8, at + 8 + size);
            }
            at += 8 + (size + 1) / 2 * 2;
        }
        throw new IllegalStateException("no VP8 frame in " + webp.length + " bytes");
    }

    /** The decoder's side of a player that takes its time: fed by the codec's callbacks, or by asking it. */
    private static final class Player extends MediaCodec.Callback {
        final byte[] frame;
        final ArrayDeque<Integer> held = new ArrayDeque<Integer>();
        int sent, came;
        boolean ended;
        String error;

        Player(byte[] frame) {
            this.frame = frame;
        }

        @Override public synchronized void onInputBufferAvailable(MediaCodec codec, int index) {
            if (sent > FRAMES) {
                return;
            }
            boolean last = sent == FRAMES;
            if (!last) {
                codec.getInputBuffer(index).put(frame);
            }
            codec.queueInputBuffer(index, 0, last ? 0 : frame.length, sent * 40000L, last ? MediaCodec.BUFFER_FLAG_END_OF_STREAM : 0);
            sent++;
        }

        @Override public synchronized void onOutputBufferAvailable(MediaCodec codec, int index, MediaCodec.BufferInfo info) {
            ended |= (info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0;
            came += info.size > 0 ? 1 : 0;
            held.add(index);
        }

        @Override public synchronized void onError(MediaCodec codec, MediaCodec.CodecException e) {
            error = e.toString();
        }

        @Override public void onOutputFormatChanged(MediaCodec codec, MediaFormat format) {}

        /** Without callbacks: whatever the codec has now. */
        void ask(MediaCodec codec) {
            for (int index; sent <= FRAMES && (index = codec.dequeueInputBuffer(2000)) >= 0; ) {
                onInputBufferAvailable(codec, index);
            }
            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            for (int index; !ended && (index = codec.dequeueOutputBuffer(info, 2000)) != MediaCodec.INFO_TRY_AGAIN_LATER; ) {
                if (index >= 0) {
                    onOutputBufferAvailable(codec, index, info);
                }
            }
        }

        synchronized int kept() {
            return held.size();
        }

        /** Gives everything back, the first of all to be shown. */
        synchronized void giveBack(MediaCodec codec, boolean show) {
            while (!held.isEmpty()) {
                codec.releaseOutputBuffer(held.remove(), show);
                show = false;
            }
        }
    }

    private static String shows(Image image, boolean opaque) {
        if (image.getWidth() != WIDTH || image.getHeight() != HEIGHT) {
            return "a picture of " + image.getWidth() + "x" + image.getHeight();
        }
        if (!opaque) {
            Image.Plane luma = image.getPlanes()[0];
            ByteBuffer bytes = luma.getBuffer();
            int above = bytes.get(8 * luma.getRowStride() + 8) & 255, below = bytes.get(56 * luma.getRowStride() + 88) & 255;
            return Math.abs(above - 82) < 16 && Math.abs(below - 41) < 16 ? null : "the luma " + above + " above " + below;  // BT.601's red and blue
        }
        try (HardwareBuffer buffer = image.getHardwareBuffer()) {
            Bitmap bitmap = Bitmap.createBitmap(WIDTH, HEIGHT, Bitmap.Config.ARGB_8888);
            new Canvas(bitmap).drawBitmap(Bitmap.wrapHardwareBuffer(buffer, ColorSpace.get(ColorSpace.Named.SRGB)), 0, 0, null);
            int above = bitmap.getPixel(8, 8), below = bitmap.getPixel(88, 56);
            boolean right = Color.red(above) > 200 && Color.blue(above) < 60 && Color.blue(below) > 200 && Color.red(below) < 60;
            return right ? null : Integer.toHexString(above) + " above " + Integer.toHexString(below);
        }
    }

    private static String play(byte[] frame, int format, boolean callbacks) throws Exception {
        HandlerThread thread = new HandlerThread("video images");
        thread.start();
        ImageReader reader = ImageReader.newInstance(1, 1, format, 3,
                format == ImageFormat.PRIVATE ? HardwareBuffer.USAGE_GPU_SAMPLED_IMAGE : HardwareBuffer.USAGE_CPU_READ_OFTEN);
        MediaCodec codec = MediaCodec.createDecoderByType(VP8);
        try {
            Player player = new Player(frame);
            if (callbacks) {
                codec.setCallback(player, new Handler(thread.getLooper()));
            }
            codec.configure(MediaFormat.createVideoFormat(VP8, WIDTH, HEIGHT), reader.getSurface(), null, 0);
            codec.start();
            // Until no more comes for a second.
            long quiet = System.nanoTime();
            for (int last = 0; System.nanoTime() - quiet < 1000000000L; ) {
                if (callbacks) {
                    Thread.sleep(20);
                } else {
                    player.ask(codec);
                }
                if (player.kept() != last) {
                    last = player.kept();
                    quiet = System.nanoTime();
                }
            }
            if (player.kept() == 0 || player.kept() > MOST) {
                return player.kept() + " pictures decoded while none came back";
            }
            boolean show = true;
            for (long end = System.nanoTime() + 20000000000L; !player.ended || player.kept() > 0; show = false) {
                if (player.error != null || System.nanoTime() > end) {
                    return player.came + " of " + FRAMES + " pictures, " + player.error;
                }
                player.giveBack(codec, show);
                if (callbacks) {
                    Thread.sleep(5);
                } else {
                    player.ask(codec);
                }
            }
            if (player.came != FRAMES) {
                return player.came + " of " + FRAMES + " pictures";
            }
            for (int i = 0; i < 500; i++) {
                try (Image image = reader.acquireNextImage()) {
                    if (image != null) {
                        return shows(image, format == ImageFormat.PRIVATE);
                    }
                }
                Thread.sleep(10);
            }
            return "no picture came to the reader";
        } finally {
            codec.release();
            reader.close();
            thread.quitSafely();
        }
    }

    static String run() throws Exception {
        byte[] frame = frame();
        String wrong = play(frame, ImageFormat.PRIVATE, true);
        if (wrong != null) {
            return "PRIVATE: " + wrong;
        }
        wrong = play(frame, ImageFormat.YUV_420_888, false);
        return wrong == null ? null : "YUV_420_888: " + wrong;
    }
}
