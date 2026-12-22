// SPDX-License-Identifier: Apache-2.0
package com.androdos.camerafixture;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.SurfaceTexture;
import android.os.Bundle;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.TextureView;
import android.view.View;
import android.widget.LinearLayout;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * Runs the camera checks one after the other away from the main thread; each
 * writes "name=ok" (or what went wrong) to files/camera.txt, the last line is
 * end=1. Which must be ok depends on the run (scripts/camera-windows-tests.py).
 * No picture is written anywhere: a check compares pixels and says ok.
 */
public class CameraActivity extends Activity {
    interface Check {
        /** null when right, else what was wrong. */
        String run() throws Exception;
    }

    LinearLayout screen;
    private Object kept;  // a camera left open for the end of the run

    synchronized void record(String key, String value) {
        try (FileOutputStream out = openFileOutput("camera.txt", MODE_APPEND)) {
            out.write((key + "=" + String.valueOf(value).replace('\n', ' ') + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            throw new IllegalStateException(e);
        }
    }

    void check(String name, Check check) {
        String result;
        try {
            result = check.run();
        } catch (Throwable e) {  // a missing native method is an Error
            StackTraceElement[] stack = e.getStackTrace();
            result = e + (stack.length > 0 ? " at " + stack[0] : "") + (stack.length > 1 ? " from " + stack[1] : "");
        }
        record(name, result == null ? "ok" : result);
    }

    void keep(Object camera) {
        kept = camera;
    }

    /** A TextureView alone in the window: its SurfaceTexture. */
    SurfaceTexture showTexture() throws InterruptedException {
        final CountDownLatch ready = new CountDownLatch(1);
        final SurfaceTexture[] made = new SurfaceTexture[1];
        runOnUiThread(new Runnable() {
            @Override public void run() {
                TextureView view = new TextureView(CameraActivity.this);
                view.setSurfaceTextureListener(new TextureView.SurfaceTextureListener() {
                    @Override public void onSurfaceTextureAvailable(SurfaceTexture texture, int width, int height) {
                        made[0] = texture;
                        ready.countDown();
                    }

                    @Override public void onSurfaceTextureSizeChanged(SurfaceTexture texture, int width, int height) {}

                    @Override public boolean onSurfaceTextureDestroyed(SurfaceTexture texture) {
                        return true;
                    }

                    @Override public void onSurfaceTextureUpdated(SurfaceTexture texture) {}
                });
                show(view);
            }
        });
        if (!ready.await(30, TimeUnit.SECONDS)) {
            throw new IllegalStateException("no SurfaceTexture");
        }
        return made[0];
    }

    /** A SurfaceView alone in the window: its holder, once it has a Surface. */
    SurfaceHolder showSurface() throws InterruptedException {
        final CountDownLatch ready = new CountDownLatch(1);
        final SurfaceHolder[] made = new SurfaceHolder[1];
        runOnUiThread(new Runnable() {
            @Override public void run() {
                SurfaceView view = new SurfaceView(CameraActivity.this);
                view.getHolder().addCallback(new SurfaceHolder.Callback() {
                    @Override public void surfaceCreated(SurfaceHolder holder) {
                        made[0] = holder;
                        ready.countDown();
                    }

                    @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {}

                    @Override public void surfaceDestroyed(SurfaceHolder holder) {}
                });
                show(view);
            }
        });
        if (!ready.await(30, TimeUnit.SECONDS)) {
            throw new IllegalStateException("no Surface");
        }
        return made[0];
    }

    private void show(View view) {
        screen.removeAllViews();
        screen.addView(view, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.MATCH_PARENT));
    }

    /** Tells the script what the window shows, or what it should do now, and waits until it has. */
    String seen(String what) throws InterruptedException {
        record("showing", what);
        File looked = new File(getFilesDir(), "seen-" + what);
        for (int i = 0; i < 900; i++) {
            if (looked.exists()) {
                return null;
            }
            Thread.sleep(100);
        }
        return "nobody looked";
    }

    /** The script gives the permission again; the answer before it is kept for a quarter of a second. */
    String given(String what) throws InterruptedException {
        String wrong = seen(what);
        Thread.sleep(500);
        return wrong;
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        deleteFile("camera.txt");
        screen = new LinearLayout(this);
        screen.setOrientation(LinearLayout.VERTICAL);
        screen.setBackgroundColor(Color.BLACK);
        setContentView(screen);
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                new Readers(CameraActivity.this).run();
                Legacy legacy = new Legacy(CameraActivity.this);
                legacy.info();
                Modern modern = new Modern(CameraActivity.this);
                modern.info();
                if (checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) {
                    legacy.run();
                    legacy.taken();
                    legacy.showTexture();
                    modern.run();
                    modern.taken();
                    modern.showTexture();
                    modern.showSurface();
                    legacy.showSurface();
                } else {
                    legacy.refused();
                    modern.refused();
                }
                record("end", "1");
            }
        }, "camera checks");
        thread.setDaemon(true);
        thread.start();
    }
}
