// SPDX-License-Identifier: Apache-2.0
package com.androdos.recorderfixture;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/**
 * Records videos one after the other away from the main thread, each to
 * files/NAME.mp4 (or .3gp); each check writes "name=ok" (or what went wrong)
 * to files/recorder.txt, the last line is end=1. The files are read outside
 * (scripts/recording_check.py): they hold the engine's test picture and tone.
 */
public class RecorderActivity extends Activity {
    interface Check {
        /** null when right, else what was wrong. */
        String run() throws Exception;
    }

    synchronized void record(String key, String value) {
        try (FileOutputStream out = openFileOutput("recorder.txt", MODE_APPEND)) {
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

    /** Where a check records to. */
    File movie(String name) {
        return new File(getFilesDir(), name);
    }

    private boolean allowed(String permission) {
        return checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        deleteFile("recorder.txt");
        TextView text = new TextView(this);
        text.setText("AndroDos recorder");
        setContentView(text);
        final boolean devices = allowed(Manifest.permission.CAMERA) && allowed(Manifest.permission.RECORD_AUDIO);
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                Recorders recorders = new Recorders(RecorderActivity.this);
                Encoders encoders = new Encoders(RecorderActivity.this);
                encoders.listed();
                if (encoders.pictures()) {
                    recorders.painted();
                    if (devices) {
                        recorders.run();
                        encoders.run();
                    } else {
                        recorders.refused();
                    }
                } else {
                    recorders.none();
                }
                record("end", "1");
            }
        }, "recorder checks");
        thread.setDaemon(true);
        thread.start();
    }
}
