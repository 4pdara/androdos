// SPDX-License-Identifier: Apache-2.0
package com.androdos.oldfixture;

import android.app.Activity;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.os.AsyncTask;
import android.os.Bundle;
import android.os.Environment;
import android.view.Gravity;
import android.widget.TextView;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.security.MessageDigest;

/**
 * What an app from before runtime permissions relies on: it holds what its
 * manifest requests from the start and never asks, writes to the shared
 * storage, and compares its own signature. Each line of files/old.txt is
 * "name=ok" or what went wrong.
 */
public class OldActivity extends Activity {
    private final StringBuilder report = new StringBuilder();

    private void line(String key, Object value) {
        report.append(key).append('=').append(String.valueOf(value).replace('\n', ' ')).append('\n');
    }

    private void holds(String name, boolean expected) {
        boolean held = checkCallingOrSelfPermission("android.permission." + name) == PackageManager.PERMISSION_GRANTED;
        line(name, held == expected ? "ok" : "held=" + held);
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        TextView view = new TextView(this);
        view.setText("Old app");
        view.setTextColor(Color.WHITE);
        view.setGravity(Gravity.CENTER);
        view.setBackgroundColor(Color.rgb(0x12, 0x6b, 0x3a));
        setContentView(view);
        for (String name : new String[] {"READ_CONTACTS", "READ_PHONE_STATE", "VIBRATE", "WRITE_EXTERNAL_STORAGE", "READ_EXTERNAL_STORAGE",
                "SYSTEM_ALERT_WINDOW", "RECORD_AUDIO", "ACCESS_COARSE_LOCATION"}) {
            holds(name, true);
        }
        for (String name : new String[] {"ACCESS_FINE_LOCATION", "CAMERA", "READ_SMS", "INSTALL_PACKAGES"}) {
            holds(name, false);
        }
        ApplicationInfo app = getApplicationInfo();
        line("target_sdk", app.targetSdkVersion);
        line("splits", app.splitSourceDirs == null ? 0 : app.splitSourceDirs.length);
        try {
            PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), PackageManager.GET_SIGNATURES);
            StringBuilder hex = new StringBuilder();
            for (byte b : MessageDigest.getInstance("SHA-256").digest(info.signatures[0].toByteArray())) {
                hex.append(String.format("%02x", b));
            }
            line("signature", info.signatures.length + " " + hex);
        } catch (Exception e) {
            line("signature", e);
        }
        File file = new File(Environment.getExternalStorageDirectory(), "old app.txt");
        try {
            FileOutputStream out = new FileOutputStream(file);
            out.write("old".getBytes("UTF-8"));
            out.close();
            byte[] read = new byte[8];
            FileInputStream in = new FileInputStream(file);
            int count = in.read(read);
            in.close();
            line("storage", count == 3 ? "ok" : count);
        } catch (IOException e) {
            line("storage", e);
        }
        String client;
        try {
            client = Class.forName("org.apache.http.impl.client.DefaultHttpClient").getName();
        } catch (ClassNotFoundException | LinkageError e) {
            client = "absent";  // the library Android adds for target API 27 and older
        }
        line("apache_http", client);
        final Context context = this;
        new AsyncTask<Void, Void, String>() {
            @Override protected String doInBackground(Void... nothing) {
                return Thread.currentThread().getName();
            }

            @Override protected void onPostExecute(String thread) {
                line("async_task", thread.startsWith("AsyncTask") ? "ok" : thread);
                line("end", 1);
                try {
                    FileOutputStream out = context.openFileOutput("old.txt", MODE_PRIVATE);
                    out.write(report.toString().getBytes("UTF-8"));
                    out.close();
                } catch (IOException e) {
                    throw new IllegalStateException(e);
                }
            }
        }.execute();
    }
}
