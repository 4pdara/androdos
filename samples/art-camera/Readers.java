// SPDX-License-Identifier: Apache-2.0
package com.androdos.camerafixture;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ImageFormat;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.media.Image;
import android.media.ImageReader;
import android.os.Handler;
import android.os.HandlerThread;
import android.view.Surface;

import java.nio.ByteBuffer;
import java.util.concurrent.Semaphore;
import java.util.concurrent.TimeUnit;

/** ImageReader without a camera: what is drawn into its Surface comes out as pixels. */
final class Readers {
    private static final int WIDTH = 64;
    private static final int HEIGHT = 48;
    private final CameraActivity activity;

    Readers(CameraActivity activity) {
        this.activity = activity;
    }

    private static void draw(Surface surface, int left, int right) {
        Canvas canvas = surface.lockCanvas(null);
        canvas.drawColor(left);
        Paint paint = new Paint();
        paint.setColor(right);
        canvas.drawRect(WIDTH / 2, 0, WIDTH, HEIGHT, paint);
        surface.unlockCanvasAndPost(canvas);
    }

    private static int pixel(Image image, int x, int y) {
        Image.Plane plane = image.getPlanes()[0];
        ByteBuffer buffer = plane.getBuffer();
        int at = y * plane.getRowStride() + x * plane.getPixelStride();
        return Color.argb(buffer.get(at + 3) & 255, buffer.get(at) & 255, buffer.get(at + 1) & 255, buffer.get(at + 2) & 255);
    }

    void run() {
        activity.check("reader_canvas", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                HandlerThread thread = new HandlerThread("reader");
                thread.start();
                final Semaphore arrived = new Semaphore(0);
                try (ImageReader reader = ImageReader.newInstance(WIDTH, HEIGHT, PixelFormat.RGBA_8888, 2)) {
                    reader.setOnImageAvailableListener(new ImageReader.OnImageAvailableListener() {
                        @Override public void onImageAvailable(ImageReader from) {
                            arrived.release();
                        }
                    }, new Handler(thread.getLooper()));
                    if (reader.acquireNextImage() != null) {
                        return "an image before anything was drawn";
                    }
                    draw(reader.getSurface(), Color.RED, 0xFF10C020);
                    if (!arrived.tryAcquire(20, TimeUnit.SECONDS)) {
                        return "onImageAvailable was not called";
                    }
                    try (Image image = reader.acquireLatestImage()) {
                        if (image == null) {
                            return "no image";
                        }
                        if (image.getWidth() != WIDTH || image.getHeight() != HEIGHT || image.getFormat() != PixelFormat.RGBA_8888
                                || image.getPlanes().length != 1 || image.getPlanes()[0].getRowStride() < 4 * WIDTH || image.getTimestamp() <= 0) {
                            return image.getWidth() + "x" + image.getHeight() + " format " + image.getFormat() + " time " + image.getTimestamp();
                        }
                        int left = pixel(image, 5, 5);
                        int right = pixel(image, WIDTH - 5, HEIGHT - 5);
                        return left == Color.RED && right == 0xFF10C020 ? null : Integer.toHexString(left) + " " + Integer.toHexString(right);
                    }
                } finally {
                    thread.quit();
                }
            }
        });
        activity.check("reader_limit", new CameraActivity.Check() {
            @Override public String run() {
                try (ImageReader reader = ImageReader.newInstance(WIDTH, HEIGHT, PixelFormat.RGBA_8888, 2)) {
                    draw(reader.getSurface(), Color.RED, Color.RED);
                    draw(reader.getSurface(), Color.BLUE, Color.BLUE);
                    Image first = reader.acquireNextImage();
                    Image second = reader.acquireNextImage();
                    if (first == null || second == null || pixel(first, 1, 1) != Color.RED || pixel(second, 1, 1) != Color.BLUE) {
                        return "not the two images in turn";
                    }
                    try {
                        reader.acquireNextImage();
                        return "a third image of two";
                    } catch (IllegalStateException expected) {
                        first.close();
                    }
                    draw(reader.getSurface(), Color.GREEN, Color.GREEN);
                    Image third = reader.acquireNextImage();
                    return third != null && pixel(third, 1, 1) == Color.GREEN ? null : "no image after one was closed";
                }
            }
        });
        activity.check("reader_latest", new CameraActivity.Check() {
            @Override public String run() {
                ImageReader reader = ImageReader.newInstance(WIDTH, HEIGHT, PixelFormat.RGBA_8888, 3);
                Surface surface = reader.getSurface();
                draw(surface, Color.RED, Color.RED);
                draw(surface, Color.GREEN, Color.GREEN);
                draw(surface, Color.BLUE, Color.BLUE);
                Image image = reader.acquireLatestImage();
                int shown = image == null ? 0 : pixel(image, 1, 1);
                boolean more = reader.acquireNextImage() != null;
                reader.close();
                return shown != Color.BLUE ? Integer.toHexString(shown) : more ? "an older image after the latest"
                        : surface.isValid() ? "the surface is valid after close" : null;
            }
        });
        activity.check("reader_formats", new CameraActivity.Check() {
            @Override public String run() {
                for (int format : new int[] {ImageFormat.YUV_420_888, ImageFormat.JPEG, ImageFormat.PRIVATE, ImageFormat.YV12, PixelFormat.RGB_565}) {
                    try (ImageReader reader = ImageReader.newInstance(640, 480, format, 2)) {
                        if (reader.getImageFormat() != format || !reader.getSurface().isValid()) {
                            return "format " + format;
                        }
                    }
                }
                return null;
            }
        });
    }
}
