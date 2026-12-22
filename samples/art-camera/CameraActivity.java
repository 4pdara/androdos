// SPDX-License-Identifier: Apache-2.0
package com.androdos.camerafixture;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.widget.LinearLayout;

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
                record("end", "1");
            }
        }, "camera checks");
        thread.setDaemon(true);
        thread.start();
    }
}
