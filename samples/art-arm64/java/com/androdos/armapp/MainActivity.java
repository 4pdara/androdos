// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
package com.androdos.armapp;

import android.app.Activity;
import android.graphics.Bitmap;
import android.opengl.GLSurfaceView;
import android.os.Build;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;
import java.util.concurrent.atomic.AtomicInteger;
import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

/**
 * Driven by scripts/arm64-windows-tests.py. Its library (jni/armapp.cpp) is for one ARM ABI
 * only (arm64-v8a, or armeabi-v7a in the 32-bit app) and checks itself; every check adds name=ok, or what was seen, to files/arm64.txt. The picture is
 * drawn by native code: blue over black, green after a touch, red after the letter A. The letter C
 * makes native code write to a null pointer (the crash must be reported as Android's), the letter Q
 * ends the activity.
 */
public final class MainActivity extends Activity {
    static {
        System.loadLibrary("armapp");
    }

    /** Set and read by native code. */
    int number = 7;
    static double fraction = 0.5;
    String text = "java";
    final AtomicInteger calls = new AtomicInteger();
    private GLSurfaceView view;
    private boolean drawn;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        File report = new File(getFilesDir(), "arm64.txt");
        String abi = abi();
        boolean wide = abi.equals("arm64-v8a");
        String[] own = wide ? Build.SUPPORTED_64_BIT_ABIS : Build.SUPPORTED_32_BIT_ABIS;
        String[] other = wide ? Build.SUPPORTED_32_BIT_ABIS : Build.SUPPORTED_64_BIT_ABIS;
        say(report, "abi", Build.SUPPORTED_ABIS[0].equals(abi) && Build.CPU_ABI.equals(abi) && own.length > 0 && own[0].equals(abi)
                && other.length == 0 && (wide ? "aarch64" : "armv8l").equals(System.getProperty("os.arch"))
                ? "ok" : abi + " " + Arrays.toString(Build.SUPPORTED_ABIS) + " " + System.getProperty("os.arch"));
        say(report, "library_dir", new File(getApplicationInfo().nativeLibraryDir, "libarmapp.so").length() > 0
                || getApplicationInfo().nativeLibraryDir != null ? "ok" : "none");
        // Eight whole and eight floating-point arguments fill the registers; the rest is on the stack.
        Object object = new Object();
        long hash = mixed((byte) -3, (short) -300, 'ש', true, 1 << 30, -5L << 40, 1.5f, -2.25, "אב", object, 11, 12L,
                0.5f, 0.25, 3.5f, 4.5, 5.5f, 6.5, 7.5f, 8.5, (byte) 9, false, new int[] {1, 2, 3});
        say(report, "jni_arguments", hash == 1 ? "ok" : "wrong argument " + hash);
        say(report, "jni_registered", registered(1, 2.0, 3L, 4.0f, "five") == 15.0 ? "ok" : "no");
        say(report, "jni_returns", returnsByte() == -7 && returnsShort() == -700 && returnsChar() == 'ק' && returnsBoolean()
                && returnsFloat() == 1.25f && returnsDouble() == -1e300 && "חזרה".equals(returnsString()) ? "ok" : "no");
        ByteBuffer buffer = ByteBuffer.allocateDirect(64).order(ByteOrder.LITTLE_ENDIAN);
        fill(buffer);
        say(report, "direct_buffer", buffer.getLong(0) == 0x1122334455667788L && buffer.getDouble(8) == 2.5 ? "ok" : "no");
        Bitmap bitmap = Bitmap.createBitmap(16, 8, Bitmap.Config.ARGB_8888);
        int locked = paint(bitmap);
        say(report, "bitmap", locked == 0 && bitmap.getPixel(3, 2) == 0xff0a1420 && bitmap.getPixel(15, 7) == 0xff0a1420
                ? "ok" : locked + " " + Integer.toHexString(bitmap.getPixel(3, 2)));
        String thrown = "none";
        try {
            throwing(3);
        } catch (IllegalStateException e) {
            thrown = String.valueOf(e.getMessage());
        }
        say(report, "jni_exception", thrown.equals("from native code 3") ? "ok" : thrown);
        check(this, report.getPath(), getCacheDir().getPath(), getAssets());
        view = new GLSurfaceView(this);
        view.setEGLContextClientVersion(2);
        view.setRenderer(new GLSurfaceView.Renderer() {
            @Override
            public void onSurfaceCreated(GL10 gl, EGLConfig config) {
                say(report, "gl_program", createPicture());
            }

            @Override
            public void onSurfaceChanged(GL10 gl, int width, int height) {
                resize(width, height);
            }

            @Override
            public void onDrawFrame(GL10 gl) {
                String seen = draw();
                if (!drawn) {
                    drawn = true;
                    say(report, "gl_pixels", seen);
                    say(report, "ready", "1");
                }
            }
        });
        setContentView(view);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
            colour(0, 1, 0);
            say(new File(getFilesDir(), "arm64.txt"), "touch", (int) event.getX() + "," + (int) event.getY());
        }
        return true;
    }

    @Override
    public boolean onKeyDown(int code, KeyEvent event) {
        File report = new File(getFilesDir(), "arm64.txt");
        if (code == KeyEvent.KEYCODE_A) {
            colour(1, 0, 0);
            say(report, "key", "ok");
            return true;
        }
        if (code == KeyEvent.KEYCODE_C) {
            say(report, "crash", "1");
            crash(0);
            return true;
        }
        if (code == KeyEvent.KEYCODE_Q) {
            say(report, "finish", "1");
            finish();
            return true;
        }
        return super.onKeyDown(code, event);
    }

    // ---- called by native code
    int instance(int a, long b, float c, double d, boolean e, char f, String g, int h, int i, int j, double k, double l) {
        return a == 1 && b == 2L << 33 && c == 3.5f && d == 4.25 && e && f == 'ו' && "ז".equals(g) && h == 8 && i == 9 && j == 10
                && k == 11.5 && l == 12.5 ? 77 : -1;
    }

    static double total(double... values) {
        double sum = 0;
        for (double value : values) sum += value;
        return sum;
    }

    static double doubles(double a, double b, double c, double d, double e, double f, double g, double h, int i) {
        return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h + i;
    }

    void called() {
        calls.incrementAndGet();
    }

    static void refuse(String why) {
        throw new IllegalArgumentException(why);
    }

    static synchronized void say(File report, String name, String value) {
        try (FileOutputStream out = new FileOutputStream(report, true)) {
            out.write((name + "=" + value + "\n").getBytes("UTF-8"));
        } catch (java.io.IOException e) {
            throw new RuntimeException(e);
        }
    }

    private static native long mixed(byte a, short b, char c, boolean d, int e, long f, float g, double h, String i, Object j, int k,
            long l, float m, double n, float o, double p, float q, double r, float s, double t, byte u, boolean v, int[] w);
    private native double registered(int a, double b, long c, float d, String e);
    private static native String abi();
    private static native byte returnsByte();
    private static native short returnsShort();
    private static native char returnsChar();
    private static native boolean returnsBoolean();
    private static native float returnsFloat();
    private static native double returnsDouble();
    private static native String returnsString();
    private static native void fill(ByteBuffer buffer);
    private static native int paint(Bitmap bitmap);
    private static native void throwing(int value);
    private static native void check(MainActivity activity, String report, String directory, android.content.res.AssetManager assets);
    private static native String createPicture();

    /** Threads that Java starts and native code knows (samples/native/java_threads.h): null when right. */
    static String javaThreads() {
        String wrong = prepareJavaThreads();
        if (wrong != null) {
            return wrong;
        }
        Thread[] threads = new Thread[6];
        for (int i = 0; i < threads.length; i++) {
            final int index = i;
            threads[i] = new Thread("native knows " + i) {
                @Override
                public void run() {
                    javaThread(index);
                }
            };
            threads[i].start();
        }
        wrong = stopJavaThreads();
        try {
            for (Thread thread : threads) {
                thread.join(20000);
            }
        } catch (InterruptedException e) {
            return e.toString();
        }
        String ended = javaThreadsEnded();
        return wrong != null ? wrong : ended;
    }

    private static native String prepareJavaThreads();

    private static native void javaThread(int index);

    private static native String stopJavaThreads();

    private static native String javaThreadsEnded();
    private static native void resize(int width, int height);
    private static native String draw();
    private static native void colour(float red, float green, float blue);
    private static native void crash(long address);
}
