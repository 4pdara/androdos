// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.os.Looper;
import android.os.Process;
import android.view.Surface;

import java.io.ByteArrayOutputStream;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Locale;

/**
 * The PC's webcam for this app (art/framework/CAMERA-HOST.md): the natives of
 * art/framework/windows/camera_host.cpp, which reach the engine's broker
 * (engine/src/camera.cpp), and what both camera APIs say about it. The one
 * webcam is two cameras, as an emulator's is: apps that scan ask for a back
 * camera, apps that call for a front one. One of them is open at a time.
 * Without a webcam there is none. Pictures stay in memory.
 */
final class HostCamera {
    /** The cameras' ids; the back one first, as Camera.open() and CameraX look for it. */
    static final int BACK = 0;
    static final int FRONT = 1;

    /** Results of {@link #open}. */
    static final int OPENED = 0;
    static final int DENIED = 1;
    static final int NONE = 2;
    static final int BUSY = 3;
    static final int BLOCKED = 4;
    static final int FAILED = 5;
    /** The webcam stopped giving pictures (unplugged, taken by another program). */
    static final int LOST = 6;
    /** The app has the other camera open, which is the same webcam. */
    static final int OTHER = 7;

    /** Every size a preview, a picture or a photo can have, the largest first. */
    static final int[][] SIZES = {{1920, 1080}, {1440, 1080}, {1280, 960}, {1280, 720}, {1024, 768}, {800, 600}, {720, 480}, {640, 480}, {640, 360},
            {352, 288}, {320, 240}, {176, 144}};

    private static final List<String> FEATURES = Collections.unmodifiableList(Arrays.asList(PackageManager.FEATURE_CAMERA_ANY,
            PackageManager.FEATURE_CAMERA, PackageManager.FEATURE_CAMERA_FRONT));
    private static Boolean present;

    private HostCamera() {}

    // ---- Natives. Pictures are read by the thread that called next (HostCameraLoop).

    /** The webcams Windows lists, 0 or 1; opens none. */
    private static native int count();

    static native int open(int width, int height, int fps);

    static native void close();

    /** The number of a picture after that one, now the current picture; 0 when none came in time; -1 when the webcam is gone. */
    static native long next(long after, int milliseconds);

    /** The current picture's time (System.nanoTime). */
    static native long time();

    /** The current picture to a surface, as a stream of that size: 1 taken, 0 dropped, -1 no such surface. */
    static native int post(Surface surface, int width, int height, int degrees, boolean mirror);

    /** A JPEG file to an ImageReader of JPEG: as {@link #post}. */
    static native int postJpeg(Surface surface, byte[] file, long time);

    /** The current picture as NV21 or YV12 at the start of the array; false if it does not fit. */
    static native boolean copy(byte[] out, int width, int height, boolean yv12);

    /** The current picture's colours at that size, then turned clockwise. */
    private static native int[] pixels(int width, int height, int degrees);

    /** {width, height, HAL format, 0 window | 1 SurfaceTexture | 2 ImageReader, dataspace}; null when nobody takes its pictures any more. */
    static native int[] facts(Surface surface);

    // ---- What both APIs say.

    /** Whether the PC has a webcam; asked once in a run. */
    static synchronized boolean present() {
        if (present == null) {
            present = count() > 0;
            HostLog.record("camera.present " + present);
        }
        return present;
    }

    /** How many cameras the app sees. */
    static int number() {
        return present() ? 2 : 0;
    }

    static boolean exists(int id) {
        return id >= 0 && id < number();
    }

    static boolean isFeature(String name) {
        return FEATURES.contains(name) && present();
    }

    static List<String> features() {
        return present() ? FEATURES : Collections.<String>emptyList();
    }

    /**
     * Whether the user lets this app use the camera now; asks first for an app
     * that cannot ask itself (API 22 or older). Such an app opens the camera on
     * its main thread, which waits here as it waits for the camera on a device.
     */
    static boolean allowed() {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            return HostDeviceAccess.use(Manifest.permission.CAMERA, Process.myUid());
        }
        final boolean[] answer = {false};
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                answer[0] = HostDeviceAccess.use(Manifest.permission.CAMERA, Process.myUid());
            }
        }, "AndroDos camera question");
        thread.setDaemon(true);
        thread.start();
        join(thread, 0);
        return answer[0];
    }

    /** Waits for a thread, however often this one is interrupted (which it then still is). */
    static void join(Thread thread, long milliseconds) {
        boolean interrupted = false;
        long end = System.nanoTime() / 1000000 + milliseconds;
        while (thread.isAlive()) {
            long left = milliseconds == 0 ? 0 : end - System.nanoTime() / 1000000;
            if (milliseconds != 0 && left <= 0) {
                break;
            }
            try {
                thread.join(left);
            } catch (InterruptedException e) {
                interrupted = true;
            }
        }
        if (interrupted) {
            Thread.currentThread().interrupt();
        }
    }

    static boolean offered(int width, int height) {
        for (int[] size : SIZES) {
            if (size[0] == width && size[1] == height) {
                return true;
            }
        }
        return false;
    }

    /** The current picture as a photo: turned pixels, no EXIF. Null when there is no picture or no memory. */
    static byte[] jpeg(int width, int height, int degrees, int quality) {
        try {
            int[] colors = pixels(width, height, degrees);
            if (colors == null) {
                return null;
            }
            boolean sideways = degrees == 90 || degrees == 270;
            Bitmap bitmap = Bitmap.createBitmap(colors, sideways ? height : width, sideways ? width : height, Bitmap.Config.ARGB_8888);
            ByteArrayOutputStream out = new ByteArrayOutputStream(width * height / 4);
            boolean done = bitmap.compress(Bitmap.CompressFormat.JPEG, Math.max(1, Math.min(100, quality)), out);
            bitmap.recycle();
            return done ? out.toByteArray() : null;
        } catch (OutOfMemoryError e) {
            return null;
        }
    }

    /** Windows' own setting keeps every desktop program from the camera: say where it is. */
    static void explainBlocked() {
        String language = Locale.getDefault().getLanguage();
        HostToast.show("iw".equals(language) || "he".equals(language)
                ? "Windows חוסם את המצלמה. אפשר לשנות זאת בהגדרות Windows, תחת פרטיות ואבטחה, מצלמה"
                : "fr".equals(language)
                ? "Windows bloque la caméra. Vous pouvez changer cela dans les Paramètres de Windows, sous Confidentialité et sécurité, Caméra"
                : "Windows blocks the camera. You can change this in Windows Settings, under Privacy & security, Camera");
    }
}
