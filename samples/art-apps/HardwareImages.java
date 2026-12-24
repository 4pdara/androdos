// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorSpace;
import android.graphics.ImageDecoder;
import android.graphics.PixelFormat;
import android.hardware.HardwareBuffer;
import android.media.Image;
import android.media.ImageReader;
import android.opengl.EGL14;
import android.opengl.GLES20;
import android.os.Handler;
import android.os.HandlerThread;
import android.view.View;

import java.io.ByteArrayOutputStream;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.List;

/** Hardware buffers of images and bitmaps, as a Flutter app with a platform view (a map, an advertisement) uses them. */
final class HardwareImages {
    private static final long USAGE = HardwareBuffer.USAGE_GPU_SAMPLED_IMAGE | HardwareBuffer.USAGE_GPU_COLOR_OUTPUT;
    private static final int[] COLOURS = {Color.RED, Color.GREEN, Color.BLUE, Color.YELLOW, Color.CYAN};

    private HardwareImages() {}

    /** A frame drawn with OpenGL ES: one colour above, another below. */
    private static void frame(Textures.Gl gl, int width, int height, int above, int below) {
        GLES20.glEnable(GLES20.GL_SCISSOR_TEST);
        for (int part = 0; part < 2; part++) {  // the first row of OpenGL's is the lowest
            int colour = part == 0 ? below : above;
            GLES20.glScissor(0, part * height / 2, width, height / 2);
            GLES20.glClearColor(Color.red(colour) / 255f, Color.green(colour) / 255f, Color.blue(colour) / 255f, 1);
            GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
        }
        if (!EGL14.eglSwapBuffers(gl.display, gl.surface)) {
            throw new IllegalStateException("swap " + EGL14.eglGetError());
        }
    }

    /** What FlutterImageView does with a picture. */
    private static Bitmap wrap(Image image) {
        HardwareBuffer buffer = image.getHardwareBuffer();
        if (buffer == null) {
            throw new IllegalStateException("The image has no hardware buffer");
        }
        if ((buffer.getUsage() & USAGE) != USAGE || buffer.getWidth() != image.getWidth() || buffer.getHeight() != image.getHeight()
                || buffer.getFormat() != HardwareBuffer.RGBA_8888 || buffer.getLayers() != 1) {
            throw new IllegalStateException("The buffer is " + buffer.getWidth() + "x" + buffer.getHeight() + ", format " + buffer.getFormat()
                    + ", usage " + Long.toHexString(buffer.getUsage()));
        }
        Bitmap bitmap = Bitmap.wrapHardwareBuffer(buffer, ColorSpace.get(ColorSpace.Named.SRGB));
        buffer.close();
        if (bitmap == null) {
            throw new IllegalStateException("No bitmap of the buffer");
        }
        return bitmap;
    }

    /** Null when the bitmap, drawn on a canvas in memory, shows these colours. */
    private static String shows(Bitmap bitmap, int above, int below) {
        int width = bitmap.getWidth(), height = bitmap.getHeight();
        Bitmap drawn = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        new Canvas(drawn).drawBitmap(bitmap, 0, 0, null);
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                int colour = drawn.getPixel(x, y);
                if (colour != (y < height / 2 ? above : below)) {
                    return x + "," + y + " is " + Integer.toHexString(colour);
                }
            }
        }
        return null;
    }

    /** Several frames; each one's bitmap keeps its own picture after the buffer, the image and the reader are closed. */
    static String images() throws Exception {
        int width = 37, height = 22;
        List<Bitmap> bitmaps = new ArrayList<Bitmap>();
        List<Long> ids = new ArrayList<Long>();
        ImageReader reader = ImageReader.newInstance(width, height, PixelFormat.RGBA_8888, 3, USAGE);
        Textures.Gl gl = new Textures.Gl(reader.getSurface());
        try {
            for (int i = 0; i < 8; i++) {
                frame(gl, width, height, COLOURS[i % 5], COLOURS[(i + 1) % 5]);
                Image image = null;
                for (int wait = 0; wait < 500 && (image = reader.acquireNextImage()) == null; wait++) {
                    Thread.sleep(10);
                }
                if (image == null) {
                    return "frame " + i + " did not come";
                }
                Bitmap bitmap = wrap(image);
                HardwareBuffer again = image.getHardwareBuffer();
                ids.add(again.getId());
                again.close();
                image.close();
                if (bitmap.isMutable() || !ColorSpace.get(ColorSpace.Named.SRGB).equals(bitmap.getColorSpace())) {
                    return "the bitmap can change, or its colour space is " + bitmap.getColorSpace();
                }
                String wrong = shows(bitmap, COLOURS[i % 5], COLOURS[(i + 1) % 5]);
                if (wrong != null) {
                    return "frame " + i + ": " + wrong;
                }
                bitmaps.add(bitmap);
            }
        } finally {
            gl.close();
            reader.close();
        }
        if (new java.util.HashSet<Long>(ids).size() != ids.size()) {  // an engine keeps textures by it
            return "two pictures' buffers have one id: " + ids;
        }
        for (int i = 0; i < bitmaps.size(); i++) {
            String wrong = shows(bitmaps.get(i), COLOURS[i % 5], COLOURS[(i + 1) % 5]);
            if (wrong != null) {
                return "frame " + i + " after the others: " + wrong;
            }
        }
        return null;
    }

    private static Bitmap picture() {
        Bitmap bitmap = Bitmap.createBitmap(6, 4, Bitmap.Config.ARGB_8888);
        bitmap.eraseColor(Color.RED);
        for (int x = 0; x < 6; x++) {
            bitmap.setPixel(x, 2, Color.BLUE);
            bitmap.setPixel(x, 3, Color.BLUE);
        }
        return bitmap;
    }

    /** Bitmaps asked for as Config.HARDWARE have their picture, and a buffer that shows it. */
    static String bitmaps() throws Exception {
        Bitmap source = picture();
        try {
            source.getHardwareBuffer();
            return "a bitmap that can change gave a hardware buffer";
        } catch (IllegalStateException expected) {
            // as on a device
        }
        ByteArrayOutputStream png = new ByteArrayOutputStream();
        source.compress(Bitmap.CompressFormat.PNG, 100, png);
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inPreferredConfig = Bitmap.Config.HARDWARE;
        String[] names = {"copy", "copy of RGB_565", "BitmapFactory", "ImageDecoder"};
        Bitmap[] all = {source.copy(Bitmap.Config.HARDWARE, false), source.copy(Bitmap.Config.RGB_565, false).copy(Bitmap.Config.HARDWARE, false),
            BitmapFactory.decodeByteArray(png.toByteArray(), 0, png.size(), options),
            ImageDecoder.decodeBitmap(ImageDecoder.createSource(ByteBuffer.wrap(png.toByteArray())))};
        for (int i = 0; i < all.length; i++) {
            String wrong = all[i] == null ? "none" : all[i].isMutable() ? "can change" : shows(all[i], Color.RED, Color.BLUE);
            if (wrong != null) {
                return names[i] + ": " + wrong;
            }
            HardwareBuffer buffer = all[i].getHardwareBuffer();
            if (buffer.getWidth() != 6 || buffer.getHeight() != 4 || (buffer.getUsage() & HardwareBuffer.USAGE_GPU_SAMPLED_IMAGE) == 0) {
                return names[i] + ": buffer " + buffer.getWidth() + "x" + buffer.getHeight() + ", usage " + Long.toHexString(buffer.getUsage());
            }
            Bitmap wrapped = Bitmap.wrapHardwareBuffer(buffer, all[i].getColorSpace());
            buffer.close();
            all[i].recycle();
            wrong = wrapped == null ? "none" : shows(wrapped, Color.RED, Color.BLUE);
            if (wrong != null) {
                return names[i] + ", wrapped: " + wrong;
            }
        }
        return null;
    }

    /** For the native check: the buffer of a bitmap, red above and blue below. */
    static HardwareBuffer buffer() {
        return picture().copy(Bitmap.Config.HARDWARE, false).getHardwareBuffer();
    }

    /** What FlutterImageView shows: frames an engine draws with OpenGL ES, on the window's hardware canvas. The last one is blue. */
    static final class FrameView extends View implements ImageReader.OnImageAvailableListener {
        private static final int SIZE = 64, FRAMES = 24;
        private final Activity activity;
        private final ImageReader reader = ImageReader.newInstance(SIZE, SIZE, PixelFormat.RGBA_8888, 3, USAGE);
        private Bitmap bitmap;
        private int shown;

        FrameView(Activity activity) {
            super(activity);
            this.activity = activity;
            reader.setOnImageAvailableListener(this, new Handler(android.os.Looper.getMainLooper()));
            HandlerThread thread = new HandlerThread("engine");
            thread.start();
            new Handler(thread.getLooper()).post(new Runnable() {
                @Override public void run() {
                    try {
                        Textures.Gl gl = new Textures.Gl(reader.getSurface());
                        for (int i = FRAMES - 1; i >= 0; i--) {
                            int colour = i == 0 ? Color.BLUE : i % 2 == 0 ? Color.YELLOW : Color.MAGENTA;
                            frame(gl, SIZE, SIZE, colour, colour);
                            Thread.sleep(80);
                        }
                        gl.close();
                    } catch (Throwable e) {
                        AppsActivity.record(FrameView.this.activity, "flutter_image_thread", String.valueOf(e));
                    }
                }
            });
        }

        @Override public void onImageAvailable(ImageReader from) {
            Image image = from.acquireLatestImage();
            if (image == null) {
                return;
            }
            try {
                bitmap = wrap(image);
                invalidate();
            } catch (Throwable e) {
                AppsActivity.record(activity, "flutter_image", String.valueOf(e));
            } finally {
                image.close();
            }
        }

        @Override protected void onDraw(Canvas canvas) {
            if (bitmap == null) {
                return;
            }
            canvas.drawBitmap(bitmap, null, new android.graphics.Rect(0, 0, getWidth(), getHeight()), null);
            if (++shown == 3) {
                AppsActivity.record(activity, "flutter_image", canvas.isHardwareAccelerated() ? "ok" : "not a hardware canvas");
            }
        }
    }
}
