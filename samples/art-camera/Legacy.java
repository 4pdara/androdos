// SPDX-License-Identifier: Apache-2.0
package com.androdos.camerafixture;

import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.SurfaceTexture;
import android.hardware.Camera;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.TextureView;

import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** android.hardware.Camera, as older photo apps and barcode scanners use it. */
@SuppressWarnings("deprecation")
final class Legacy {
    private static final int WIDTH = 640;
    private static final int HEIGHT = 480;
    private final CameraActivity activity;

    Legacy(CameraActivity activity) {
        this.activity = activity;
    }

    private interface Use {
        String with(Camera camera) throws Exception;
    }

    /** One use of an opened camera with a preview that nobody shows. */
    private void check(String name, final Use use) {
        activity.check(name, new CameraActivity.Check() {
            @Override public String run() throws Exception {
                Camera camera = Camera.open(0);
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
                if (count != 1) {
                    return count + " cameras";
                }
                Camera.CameraInfo info = new Camera.CameraInfo();
                Camera.getCameraInfo(0, info);
                PackageManager packages = activity.getPackageManager();
                boolean any = packages.hasSystemFeature(PackageManager.FEATURE_CAMERA_ANY);
                boolean front = packages.hasSystemFeature(PackageManager.FEATURE_CAMERA_FRONT);
                boolean back = packages.hasSystemFeature(PackageManager.FEATURE_CAMERA);
                return info.facing == Camera.CameraInfo.CAMERA_FACING_FRONT && info.orientation == 0 && any && front && !back ? null
                        : "facing " + info.facing + " orientation " + info.orientation + " features " + any + " " + front + " " + back;
            }
        });
    }

    /** Without the user's decision. */
    void refused() {
        activity.check("camera1_refused", new CameraActivity.Check() {
            @Override public String run() {
                try {
                    Camera.open(0).release();
                    return "opened";
                } catch (RuntimeException e) {
                    return "Fail to connect to camera service".equals(e.getMessage()) ? null : e.toString();
                }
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
        check("camera1_busy", new Use() {
            @Override public String with(Camera camera) {
                try {
                    Camera.open(0).release();
                    return "opened twice";
                } catch (RuntimeException expected) {
                    return null;
                }
            }
        });
        activity.check("camera1_released", new CameraActivity.Check() {
            @Override public String run() {
                Camera camera = Camera.open(0);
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

    /** A preview in a TextureView, until the script has seen the window. */
    void showTexture() {
        activity.check("camera1_texture", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                final CountDownLatch ready = new CountDownLatch(1);
                final TextureView[] view = new TextureView[1];
                activity.runOnUiThread(new Runnable() {
                    @Override public void run() {
                        view[0] = new TextureView(activity);
                        view[0].setSurfaceTextureListener(new TextureView.SurfaceTextureListener() {
                            @Override public void onSurfaceTextureAvailable(SurfaceTexture texture, int width, int height) {
                                ready.countDown();
                            }

                            @Override public void onSurfaceTextureSizeChanged(SurfaceTexture texture, int width, int height) {}

                            @Override public boolean onSurfaceTextureDestroyed(SurfaceTexture texture) {
                                return true;
                            }

                            @Override public void onSurfaceTextureUpdated(SurfaceTexture texture) {}
                        });
                        activity.show(view[0]);
                    }
                });
                if (!ready.await(30, TimeUnit.SECONDS)) {
                    return "no SurfaceTexture";
                }
                Camera camera = Camera.open(0);
                try {
                    camera.setPreviewTexture(view[0].getSurfaceTexture());
                    camera.startPreview();
                    return activity.seen("texture");
                } finally {
                    camera.release();
                }
            }
        });
    }

    /** A preview in a SurfaceView, which still runs when the window closes. */
    void showSurface() {
        activity.check("camera1_surface", new CameraActivity.Check() {
            @Override public String run() throws Exception {
                final CountDownLatch ready = new CountDownLatch(1);
                final SurfaceView[] view = new SurfaceView[1];
                activity.runOnUiThread(new Runnable() {
                    @Override public void run() {
                        view[0] = new SurfaceView(activity);
                        view[0].getHolder().addCallback(new SurfaceHolder.Callback() {
                            @Override public void surfaceCreated(SurfaceHolder holder) {
                                ready.countDown();
                            }

                            @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {}

                            @Override public void surfaceDestroyed(SurfaceHolder holder) {}
                        });
                        activity.show(view[0]);
                    }
                });
                if (!ready.await(30, TimeUnit.SECONDS)) {
                    return "no Surface";
                }
                Camera camera = Camera.open(0);
                activity.keep(camera);
                camera.setPreviewDisplay(view[0].getHolder());
                camera.startPreview();
                return activity.seen("surface");
            }
        });
    }
}
