// SPDX-License-Identifier: Apache-2.0
package com.androdos.camerafixture;

import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.SurfaceTexture;
import android.hardware.Camera;
import android.view.SurfaceHolder;

import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** android.hardware.Camera, as older photo apps and barcode scanners use it. */
@SuppressWarnings("deprecation")
final class Legacy {
    private static final int WIDTH = 640;
    private static final int HEIGHT = 480;
    private static final int BACK = 0;
    private static final int FRONT = 1;
    private static final int[] FACING = {Camera.CameraInfo.CAMERA_FACING_BACK, Camera.CameraInfo.CAMERA_FACING_FRONT};
    private final CameraActivity activity;

    Legacy(CameraActivity activity) {
        this.activity = activity;
    }

    private interface Use {
        String with(Camera camera) throws Exception;
    }

    /** One use of an opened camera with a preview that nobody shows. */
    private void check(String name, Use use) {
        check(name, BACK, use);
    }

    private void check(String name, final int id, final Use use) {
        activity.check(name, new CameraActivity.Check() {
            @Override public String run() throws Exception {
                Camera camera = id == BACK ? Camera.open() : Camera.open(id);  // without a number: the back one
                SurfaceTexture nowhere = new SurfaceTexture(0);
                try {
                    camera.setPreviewTexture(nowhere);
                    return use.with(camera);
                } finally {
                    camera.release();
                    nowhere.release();
                }
            }
        });
    }

    /** What an app may ask without any permission. */
    void info() {
        activity.check("camera1_info", new CameraActivity.Check() {
            @Override public String run() {
                int count = Camera.getNumberOfCameras();
                if (count != FACING.length) {
                    return count + " cameras";
                }
                for (int id = 0; id < count; id++) {
                    Camera.CameraInfo info = new Camera.CameraInfo();
                    Camera.getCameraInfo(id, info);
                    if (info.facing != FACING[id] || info.orientation != 0) {
                        return id + " facing " + info.facing + " orientation " + info.orientation;
                    }
                }
                PackageManager packages = activity.getPackageManager();
                boolean any = packages.hasSystemFeature(PackageManager.FEATURE_CAMERA_ANY);
                boolean front = packages.hasSystemFeature(PackageManager.FEATURE_CAMERA_FRONT);
                boolean back = packages.hasSystemFeature(PackageManager.FEATURE_CAMERA);
                return any && front && back ? null : "features " + any + " " + front + " " + back;
            }
        });
    }

    /** Without the user's decision. */
    void refused() {
        activity.check("camera1_refused", new CameraActivity.Check() {
            @Override public String run() {
                String back = refusal(BACK);
                return back != null ? back : refusal(FRONT);
            }
        });
    }

    /** null when that camera cannot be opened, as Android says it. */
    private static String refusal(int id) {
        try {
            Camera.open(id).release();
            return id + " opened";
        } catch (RuntimeException e) {
            return "Fail to connect to camera service".equals(e.getMessage()) ? null : e.toString();
        }
    }

    /** null once the preview's pictures are black, or the webcam's again. */
    private static String until(Camera camera, boolean black) throws InterruptedException {
        final ArrayBlockingQueue<byte[]> pictures = new ArrayBlockingQueue<>(1);
        for (int i = 0; i < 200; i++) {
            camera.setOneShotPreviewCallback(new Camera.PreviewCallback() {
                @Override public void onPreviewFrame(byte[] data, Camera from) {
                    pictures.offer(data);
                }
            });
            byte[] picture = pictures.poll(20, TimeUnit.SECONDS);
            if (picture == null) {
                return "the preview stood still, " + (black ? "blocked" : "allowed again");
            }
            if (Pictures.black(picture) == black) {
                return null;
            }
            Thread.sleep(50);
        }
        return black ? "not black" : "still black";
    }

    /** The user blocks the camera while it is open, then allows it again. */
    void taken() {
        check("camera1_taken", new Use() {
            @Override public String with(Camera camera) throws Exception {
                final ArrayBlockingQueue<Integer> errors = new ArrayBlockingQueue<>(8);
                camera.setErrorCallback(new Camera.ErrorCallback() {
                    @Override public void onError(int error, Camera from) {
                        errors.offer(error);
                    }
                });
                camera.startPreview();
                Thread.sleep(1500);  // longer than the engine waits between two looks
                if (!errors.isEmpty()) {
                    return "error " + errors.peek() + " while it was allowed";
                }
                String wrong = activity.seen("take1");
                if (wrong == null) {
                    wrong = until(camera, true);
                }
                if (wrong == null) {
                    camera.stopPreview();
                    Thread.sleep(3000);  // the webcam's use ends, and a preview starts anew while it is blocked
                    camera.startPreview();
                    wrong = until(camera, true);
                }
                String given = activity.given("give1");
                if (wrong == null) {
                    wrong = given != null ? given : until(camera, false);
                }
                return wrong != null || errors.isEmpty() ? wrong : "error " + errors.peek();
            }
        });
    }

    void run() {
        check("camera1_callback", new Use() {
            @Override public String with(Camera camera) throws Exception {
                final ArrayBlockingQueue<byte[]> pictures = new ArrayBlockingQueue<>(64);
                Camera.Parameters parameters = camera.getParameters();
                parameters.setPictureSize(WIDTH, HEIGHT);  // nothing larger is opened, so no part of the square is cut off
                camera.setParameters(parameters);
                camera.setPreviewCallback(new Camera.PreviewCallback() {
                    @Override public void onPreviewFrame(byte[] data, Camera from) {
                        pictures.offer(data);
                    }
                });
                camera.startPreview();
                int moved = 0;
                int last = -1;
                for (int i = 0; i < 6; i++) {
                    byte[] data = pictures.poll(20, TimeUnit.SECONDS);
                    if (data == null) {
                        return "no picture " + i;
                    }
                    if (data.length != WIDTH * HEIGHT * 3 / 2 || !Pictures.STRAIGHT.equals(Pictures.read(data, WIDTH, HEIGHT))) {
                        return data.length + " bytes " + Pictures.read(data, WIDTH, HEIGHT);
                    }
                    int square = Pictures.square(data, WIDTH, HEIGHT);
                    moved += square >= 0 && last >= 0 && square != last ? 1 : 0;
                    last = square;
                }
                camera.setPreviewCallback(null);
                camera.stopPreview();
                return moved >= 3 ? null : "the square moved " + moved + " times, last at " + last;
            }
        });
        check("camera1_buffers", new Use() {
            @Override public String with(Camera camera) throws Exception {
                final ArrayBlockingQueue<byte[]> pictures = new ArrayBlockingQueue<>(64);
                byte[] buffer = new byte[WIDTH * HEIGHT * 3 / 2];
                camera.addCallbackBuffer(buffer);
                camera.setPreviewCallbackWithBuffer(new Camera.PreviewCallback() {
                    @Override public void onPreviewFrame(byte[] data, Camera from) {
                        pictures.offer(data);
                    }
                });
                camera.startPreview();
                byte[] first = pictures.poll(20, TimeUnit.SECONDS);
                if (first != buffer) {
                    return first == null ? "no picture" : "another array";
                }
                if (pictures.poll(500, TimeUnit.MILLISECONDS) != null) {
                    return "a picture without a buffer";
                }
                camera.addCallbackBuffer(buffer);
                return pictures.poll(20, TimeUnit.SECONDS) == buffer && Pictures.STRAIGHT.equals(Pictures.read(buffer, WIDTH, HEIGHT)) ? null : "no second picture";
            }
        });
        check("camera1_parameters", new Use() {
            @Override public String with(Camera camera) {
                Camera.Parameters parameters = camera.getParameters();
                if (parameters.getPreviewSize().width != WIDTH || !parameters.getSupportedPreviewSizes().contains(camera.new Size(1280, 720))
                        || parameters.getSupportedFlashModes() != null || parameters.isZoomSupported() || parameters.getSupportedPreviewFpsRange().isEmpty()
                        || !Camera.Parameters.FOCUS_MODE_FIXED.equals(parameters.getFocusMode())) {
                    return "defaults " + parameters.flatten();
                }
                parameters.setPreviewSize(1280, 720);
                parameters.setPictureSize(1920, 1080);
                parameters.setJpegQuality(80);
                camera.setParameters(parameters);
                parameters = camera.getParameters();
                if (parameters.getPreviewSize().width != 1280 || parameters.getPictureSize().height != 1080 || parameters.getJpegQuality() != 80) {
                    return "kept " + parameters.flatten();
                }
                parameters.setPreviewSize(1234, 100);
                try {
                    camera.setParameters(parameters);
                    return "a size it does not have";
                } catch (RuntimeException expected) {
                    return camera.getParameters().getPreviewSize().width == 1280 ? null : "changed";
                }
            }
        });
        photo("camera1_photo", 0, 1280, 720, Pictures.STRAIGHT);
        photo("camera1_photo_turned", 90, 720, 1280, "BRWG");
        check("camera1_focus", new Use() {
            @Override public String with(Camera camera) throws Exception {
                final CountDownLatch focused = new CountDownLatch(1);
                camera.startPreview();
                camera.autoFocus(new Camera.AutoFocusCallback() {
                    @Override public void onAutoFocus(boolean success, Camera from) {
                        if (success) {
                            focused.countDown();
                        }
                    }
                });
                return focused.await(20, TimeUnit.SECONDS) ? null : "no focus";
            }
        });
        check("camera1_busy", new Use() {  // one webcam: neither again nor as the other camera
            @Override public String with(Camera camera) {
                String back = refusal(BACK);
                return back != null ? back : refusal(FRONT);
            }
        });
        check("camera1_front", FRONT, new Use() {
            @Override public String with(Camera camera) throws Exception {
                String wrong = refusal(BACK);
                if (wrong != null) {
                    return wrong;
                }
                final ArrayBlockingQueue<byte[]> pictures = new ArrayBlockingQueue<>(1);
                camera.setOneShotPreviewCallback(new Camera.PreviewCallback() {
                    @Override public void onPreviewFrame(byte[] data, Camera from) {
                        pictures.offer(data);
                    }
                });
                camera.startPreview();
                byte[] data = pictures.poll(20, TimeUnit.SECONDS);  // only what is shown is mirrored
                return data == null ? "no picture" : Pictures.STRAIGHT.equals(Pictures.read(data, WIDTH, HEIGHT)) ? null : Pictures.read(data, WIDTH, HEIGHT);
            }
        });
        activity.check("camera1_released", new CameraActivity.Check() {
            @Override public String run() {
                Camera camera = Camera.open(BACK);
                camera.release();
                camera.release();
                try {
                    camera.getParameters();
                    return "used after release";
                } catch (RuntimeException e) {
                    return String.valueOf(e.getMessage()).contains("after Camera.release()") ? null : e.toString();
                }
            }
        });
    }

    private void photo(String name, final int rotation, final int width, final int height, final String expected) {
        check(name, new Use() {
            @Override public String with(Camera camera) throws Exception {
                Camera.Parameters parameters = camera.getParameters();
                parameters.setRotation(rotation);
                camera.setParameters(parameters);
                camera.startPreview();
                final CountDownLatch shutter = new CountDownLatch(1);
                final ArrayBlockingQueue<byte[]> files = new ArrayBlockingQueue<>(1);
                camera.takePicture(new Camera.ShutterCallback() {
                    @Override public void onShutter() {
                        shutter.countDown();
                    }
                }, null, new Camera.PictureCallback() {
                    @Override public void onPictureTaken(byte[] data, Camera from) {
                        files.offer(data == null ? new byte[0] : data);
                    }
                });
                byte[] file = files.poll(30, TimeUnit.SECONDS);
                if (file == null || shutter.getCount() != 0) {
                    return "photo " + (file != null) + " shutter " + (shutter.getCount() == 0);
                }
                Bitmap bitmap = BitmapFactory.decodeByteArray(file, 0, file.length);
                if (bitmap == null) {
                    return file.length + " bytes are no picture";
                }
                return bitmap.getWidth() == width && bitmap.getHeight() == height && expected.equals(Pictures.read(bitmap)) ? null
                        : bitmap.getWidth() + "x" + bitmap.getHeight() + " " + Pictures.read(bitmap);
            }
        });
    }

    /** The back camera's preview in a TextureView, until the script has seen the window. */
    void showTexture() {
        activity.check("camera1_texture", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                SurfaceTexture texture = activity.showTexture();
                Camera camera = Camera.open(BACK);
                try {
                    camera.setPreviewTexture(texture);
                    camera.startPreview();
                    return activity.seen("texture");
                } finally {
                    camera.release();
                }
            }
        });
    }

    /** The front camera's preview in a SurfaceView, which still runs when the window closes. */
    void showSurface() {
        activity.check("camera1_surface", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                SurfaceHolder holder = activity.showSurface();
                Camera camera = Camera.open(FRONT);
                activity.keep(camera);
                camera.setPreviewDisplay(holder);
                camera.startPreview();
                return activity.seen("surface");
            }
        });
    }
}
