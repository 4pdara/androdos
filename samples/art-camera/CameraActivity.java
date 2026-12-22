// SPDX-License-Identifier: Apache-2.0
package com.androdos.camerafixture;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.os.Bundle;
import android.view.View;
import android.widget.LinearLayout;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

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

    /** On the main thread: this view alone fills the window. */
    void show(View view) {
        screen.removeAllViews();
        screen.addView(view, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.MATCH_PARENT));
    }

    /** Tells the script what the window shows and waits until it has looked. */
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
                if (checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) {
                    legacy.run();
                    legacy.showTexture();
                    legacy.showSurface();
                } else {
                    legacy.refused();
                }
                record("end", "1");
            }
        }, "camera checks");
        thread.setDaemon(true);
        thread.start();
    }
}
