// SPDX-License-Identifier: Apache-2.0
package com.androdos.camerafixture;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.ImageFormat;
import android.graphics.SurfaceTexture;
import android.hardware.camera2.CameraAccessException;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.CaptureResult;
import android.hardware.camera2.TotalCaptureResult;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.media.Image;
import android.media.ImageReader;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Size;
import android.view.Surface;

import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.TimeUnit;

/** android.hardware.camera2, with the streams CameraX asks for: a preview, pictures to analyse and a photo. */
final class Modern {
    private static final String BACK = "0";
    private static final String FRONT = "1";
    private final CameraActivity activity;
    private final CameraManager manager;

    Modern(CameraActivity activity) {
        this.activity = activity;
        manager = (CameraManager) activity.getSystemService(Context.CAMERA_SERVICE);
    }

    private static final class Opened implements AutoCloseable {
        final HandlerThread thread = new HandlerThread("camera2");
        final Handler handler;
        final BlockingQueue<Object> events = new ArrayBlockingQueue<>(16);
        final Set<Long> results = ConcurrentHashMap.newKeySet();
        CameraDevice device;
        CameraCaptureSession session;

        Opened(CameraManager manager, String id) throws Exception {
            thread.start();
            handler = new Handler(thread.getLooper());
            try {
                manager.openCamera(id, new CameraDevice.StateCallback() {
                    @Override public void onOpened(CameraDevice camera) {
                        events.offer(camera);
                    }

                    @Override public void onDisconnected(CameraDevice camera) {
                        events.offer("disconnected");
                    }

                    @Override public void onError(CameraDevice camera, int error) {
                        events.offer("error " + error);
                    }
                }, handler);
                device = (CameraDevice) next(CameraDevice.class);
            } catch (Exception e) {
                thread.quit();
                throw e;
            }
        }

        private Object next(Class<?> type) throws InterruptedException {
            Object event = events.poll(30, TimeUnit.SECONDS);
            if (!type.isInstance(event)) {
                throw new IllegalStateException("instead of " + type.getSimpleName() + ": " + event);
            }
            return event;
        }

        /** A session of these surfaces with a repeating request to the first ones. */
        @SuppressWarnings("deprecation")
        void preview(List<Surface> surfaces, int repeated) throws Exception {
            device.createCaptureSession(surfaces, new CameraCaptureSession.StateCallback() {
                @Override public void onConfigured(CameraCaptureSession made) {
                    events.offer(made);
                }

                @Override public void onConfigureFailed(CameraCaptureSession made) {
                    events.offer("configuration failed");
                }
            }, handler);
            session = (CameraCaptureSession) next(CameraCaptureSession.class);
            CaptureRequest.Builder request = device.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
            for (Surface surface : surfaces.subList(0, repeated)) {
                request.addTarget(surface);
            }
            session.setRepeatingRequest(request.build(), callback(), handler);
        }

        CameraCaptureSession.CaptureCallback callback() {
            return new CameraCaptureSession.CaptureCallback() {
                @Override public void onCaptureCompleted(CameraCaptureSession from, CaptureRequest request, TotalCaptureResult result) {
                    results.add(result.get(CaptureResult.SENSOR_TIMESTAMP));
                }
            };
        }

        @Override
        public void close() {
            if (device != null) {
                device.close();
            }
            thread.quitSafely();
        }
    }

    private static Image image(ImageReader reader) throws InterruptedException {
        for (int i = 0; i < 300; i++) {
            Image image = reader.acquireLatestImage();
            if (image != null) {
                return image;
            }
            Thread.sleep(100);
        }
        throw new IllegalStateException("no image");
    }

    void info() {
        activity.check("camera2_info", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                String[] ids = manager.getCameraIdList();
                if (!Arrays.equals(ids, new String[] {BACK, FRONT}) || !manager.getConcurrentCameraIds().isEmpty()) {
                    return Arrays.toString(ids) + " at once " + manager.getConcurrentCameraIds();
                }
                String back = info(BACK, CameraCharacteristics.LENS_FACING_BACK);
                return back != null ? back : info(FRONT, CameraCharacteristics.LENS_FACING_FRONT);
            }

            private String info(String id, int expected) throws Exception {
                CameraCharacteristics camera = manager.getCameraCharacteristics(id);
                StreamConfigurationMap map = camera.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
                Integer facing = camera.get(CameraCharacteristics.LENS_FACING);
                Integer level = camera.get(CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL);
                if (facing != expected || level != CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL_LIMITED) {
                    return "facing " + facing + " level " + level;
                }
                for (Size[] sizes : new Size[][] {map.getOutputSizes(ImageFormat.JPEG), map.getOutputSizes(ImageFormat.YUV_420_888),
                        map.getOutputSizes(SurfaceTexture.class)}) {
                    if (!Arrays.asList(sizes).contains(new Size(1280, 720))) {
                        return Arrays.toString(sizes);
                    }
                }
                return camera.getKeys().size() > 40 && camera.getAvailableCaptureRequestKeys().contains(CaptureRequest.JPEG_ORIENTATION) ? null
                        : camera.getKeys().size() + " keys";
            }
        });
    }

    void refused() {
        activity.check("camera2_refused", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                String back = refusal(BACK);
                return back != null ? back : refusal(FRONT);
            }
        });
    }

    /** null when that camera cannot be opened without the permission. */
    private String refusal(String id) throws Exception {
        try (Opened opened = new Opened(manager, id)) {
            return id + " opened";
        } catch (SecurityException expected) {
            return null;
        }
    }

    /** The user blocks the camera while it is open: black pictures; a new open is refused until it is allowed again. */
    void taken() {
        activity.check("camera2_taken", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                try (Opened opened = new Opened(manager, FRONT);
                        ImageReader reader = ImageReader.newInstance(640, 480, ImageFormat.YUV_420_888, 3)) {
                    opened.preview(Arrays.asList(reader.getSurface()), 1);
                    image(reader).close();
                    String wrong = activity.seen("take2");
                    boolean black = false;
                    for (int i = 0; i < 200 && wrong == null && !black; i++) {
                        try (Image image = image(reader)) {
                            black = Pictures.black(image);
                        }
                    }
                    Object event = opened.events.poll();
                    if (wrong != null || !black || event != null) {
                        return wrong + " black " + black + " event " + event;
                    }
                }
                String wrong = refusal(FRONT);
                return wrong != null ? wrong : activity.given("give2");
            }
        });
    }

    void run() {
        activity.check("camera2_analysis", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                try (Opened opened = new Opened(manager, BACK);
                        ImageReader reader = ImageReader.newInstance(640, 480, ImageFormat.YUV_420_888, 3)) {
                    opened.preview(Arrays.asList(reader.getSurface()), 1);
                    long last = 0;
                    for (int i = 0; i < 5; i++) {
                        try (Image image = image(reader)) {
                            if (!Pictures.STRAIGHT.equals(Pictures.read(image)) || image.getTimestamp() <= last) {
                                return Pictures.read(image) + " at " + image.getTimestamp() + " after " + last;
                            }
                            last = image.getTimestamp();
                        }
                    }
                    for (int i = 0; i < 100 && !opened.results.contains(last); i++) {
                        Thread.sleep(50);
                    }
                    return opened.results.contains(last) ? null : "no result of the last image's time in " + opened.results.size();
                }
            }
        });
        photo("camera2_photo", 0, Pictures.STRAIGHT);
        photo("camera2_photo_turned", 90, "BRWG");
        activity.check("camera2_busy", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                try (Opened opened = new Opened(manager, BACK)) {
                    // CameraManager throws for the open camera; for another one it tells the callback alone.
                    String wrong = busy(BACK, "reason " + CameraAccessException.CAMERA_IN_USE);
                    return wrong != null ? wrong : busy(FRONT, "instead of CameraDevice: error " + CameraDevice.StateCallback.ERROR_MAX_CAMERAS_IN_USE);
                }
            }

            private String busy(String id, String expected) throws Exception {
                String said;
                try (Opened again = new Opened(manager, id)) {
                    said = "opened too";
                } catch (CameraAccessException e) {
                    said = "reason " + e.getReason();
                } catch (IllegalStateException e) {
                    said = e.getMessage();
                }
                return expected.equals(said) ? null : id + " " + said;
            }
        });
    }

    /** A photo while pictures are analysed, as CameraX takes one. */
    private void photo(String name, final int orientation, final String expected) {
        activity.check(name, new CameraActivity.Check() {
            @Override public String run() throws Exception {
                try (Opened opened = new Opened(manager, BACK);
                        ImageReader reader = ImageReader.newInstance(640, 480, ImageFormat.YUV_420_888, 3);
                        ImageReader photos = ImageReader.newInstance(1280, 720, ImageFormat.JPEG, 1)) {
                    opened.preview(Arrays.asList(reader.getSurface(), photos.getSurface()), 1);
                    image(reader).close();
                    CaptureRequest.Builder request = opened.device.createCaptureRequest(CameraDevice.TEMPLATE_STILL_CAPTURE);
                    request.addTarget(photos.getSurface());
                    request.set(CaptureRequest.JPEG_ORIENTATION, orientation);
                    opened.session.capture(request.build(), opened.callback(), opened.handler);
                    Bitmap bitmap;
                    try (Image image = image(photos)) {
                        ByteBuffer buffer = image.getPlanes()[0].getBuffer();
                        byte[] file = new byte[buffer.remaining()];
                        buffer.get(file);
                        bitmap = BitmapFactory.decodeByteArray(file, 0, file.length);
                    }
                    image(reader).close();  // the preview goes on
                    int width = orientation == 0 ? 1280 : 720;
                    return bitmap != null && bitmap.getWidth() == width && bitmap.getHeight() == 2000 - width && expected.equals(Pictures.read(bitmap)) ? null
                            : bitmap == null ? "no picture" : bitmap.getWidth() + "x" + bitmap.getHeight() + " " + Pictures.read(bitmap);
                }
            }
        });
    }

    /** The front camera's preview in a TextureView and pictures to analyse at once. */
    void showTexture() {
        activity.check("camera2_texture", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                SurfaceTexture texture = activity.showTexture();
                texture.setDefaultBufferSize(1280, 720);
                Surface surface = new Surface(texture);
                try (Opened opened = new Opened(manager, FRONT);
                        ImageReader reader = ImageReader.newInstance(640, 480, ImageFormat.YUV_420_888, 3)) {
                    opened.preview(Arrays.asList(surface, reader.getSurface()), 2);
                    String wrong = activity.seen("texture2");
                    try (Image image = image(reader)) {
                        return wrong != null ? wrong : Pictures.STRAIGHT.equals(Pictures.read(image)) ? null : Pictures.read(image);
                    }
                } finally {
                    surface.release();
                }
            }
        });
    }

    /** The back camera's. */
    void showSurface() {
        activity.check("camera2_surface", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                Surface surface = activity.showSurface().getSurface();
                try (Opened opened = new Opened(manager, BACK)) {
                    opened.preview(Arrays.asList(surface), 1);
                    return activity.seen("surface2");
                }
            }
        });
    }
}
