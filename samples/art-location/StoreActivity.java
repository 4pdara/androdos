// SPDX-License-Identifier: Apache-2.0
package com.androdos.locationfixture;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageInstaller;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.StrictMode;
import android.view.Gravity;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;

/**
 * The store fixture (art/framework/INSTALL-HOST.md): what an app that installs
 * others does. The files are not real APKs: AndroDos looks at them, not the
 * host, and in this test scripts/install-answer.py is in AndroDos's place.
 * With real APKs in files/offer it asks for those, as one app, and nothing
 * else: scripts/combined-setup-windows-test.py, with the installed AndroDos.
 * Writes what it saw to files/location.txt, one "name=value" a line, "end=1"
 * last (scripts/location-windows-tests.py).
 */
public class StoreActivity extends Activity {
    private static final String ANSWER = "com.androdos.storefixture.ANSWER";
    private final StringBuilder report = new StringBuilder();
    private final LinkedBlockingQueue<Intent> answers = new LinkedBlockingQueue<>();
    private final StringBuffer finished = new StringBuffer();
    private PackageInstaller installer;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        TextView view = new TextView(this);
        view.setBackgroundColor(Color.rgb(0x0d, 0x47, 0xa1));
        view.setTextColor(Color.WHITE);
        view.setTextSize(20);
        view.setGravity(Gravity.CENTER);
        view.setText("Store");
        setContentView(view);
        installer = getPackageManager().getPackageInstaller();
        registerReceiver(new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                answers.add(intent);
            }
        }, new IntentFilter(ANSWER), Context.RECEIVER_NOT_EXPORTED);
        installer.registerSessionCallback(new PackageInstaller.SessionCallback() {
            @Override public void onCreated(int id) {}
            @Override public void onBadgingChanged(int id) {}
            @Override public void onActiveChanged(int id, boolean active) {}
            @Override public void onProgressChanged(int id, float progress) {}
            @Override public void onFinished(int id, boolean success) {
                finished.append(success ? '+' : '-');
            }
        }, new Handler(Looper.getMainLooper()));
        new Thread(new Runnable() {
            @Override public void run() {
                try {
                    Thread.sleep(1500);
                    File[] offer = new File(getFilesDir(), "offer").listFiles();
                    if (offer != null) {
                        offer(offer);
                    } else {
                        install();
                    }
                } catch (Exception e) {
                    say("error", e);
                }
                say("end", 1);
            }
        }, "store").start();
    }

    private synchronized void say(String key, Object value) {
        report.append(key).append('=').append(value).append('\n');
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), "location.txt"))) {
            out.write(report.toString().getBytes(StandardCharsets.UTF_8));
        } catch (java.io.IOException e) {
            throw new IllegalStateException(e);
        }
    }

    private int create() throws java.io.IOException {
        return installer.createSession(new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL));
    }

    private static void write(PackageInstaller.Session session, String name, String text) throws java.io.IOException {
        byte[] bytes = text.getBytes(StandardCharsets.UTF_8);
        try (OutputStream out = session.openWrite(name, 0, bytes.length)) {
            out.write(bytes);
            session.fsync(out);
        }
    }

    private android.content.IntentSender to(int id) {
        return PendingIntent.getBroadcast(this, id, new Intent(ANSWER).setPackage(getPackageName()), PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE).getIntentSender();
    }

    /** What the app hears after a commit, as "status package"; it shows the question when it is told to. */
    private String heard() throws InterruptedException {
        return heard(60);
    }

    private String heard(int seconds) throws InterruptedException {
        StringBuilder all = new StringBuilder();
        while (true) {
            Intent answer = answers.poll(seconds, TimeUnit.SECONDS);
            if (answer == null) {
                return all.append("nothing").toString();
            }
            int status = answer.getIntExtra(PackageInstaller.EXTRA_STATUS, -9);
            if (status != PackageInstaller.STATUS_PENDING_USER_ACTION) {
                return all.append(status).append(' ').append(answer.getStringExtra(PackageInstaller.EXTRA_PACKAGE_NAME)).toString();
            }
            all.append("asked ");
            final Intent question = answer.getParcelableExtra(Intent.EXTRA_INTENT, Intent.class);
            runOnUiThread(new Runnable() {
                @Override public void run() {
                    startActivity(question);
                }
            });
        }
    }

    private void offer(File[] apks) throws Exception {
        int id = create();
        try (PackageInstaller.Session session = installer.openSession(id)) {
            for (File apk : apks) {
                try (OutputStream out = session.openWrite(apk.getName(), 0, apk.length())) {
                    java.nio.file.Files.copy(apk.toPath(), out);
                    session.fsync(out);
                }
            }
            session.commit(to(id));
        }
        say("offered", apks.length);
        say("answer", heard(600));
    }

    private void install() throws Exception {
        say("may", getPackageManager().canRequestPackageInstalls());
        int first;
        try {
            first = create();
        } catch (SecurityException e) {
            say("refused", e.getMessage());
            return;
        }
        try (PackageInstaller.Session session = installer.openSession(first)) {
            write(session, "base.apk", "the base");
            write(session, "split \u05e2\u05d1\u05e8\u05d9\u05ea.apk", "a part");
            say("names", Arrays.toString(session.getNames()));
            try (InputStream in = session.openRead("base.apk")) {
                byte[] some = new byte[20];
                say("read", new String(some, 0, in.read(some), StandardCharsets.UTF_8));
            }
            session.setStagingProgress(1);
            say("mine", installer.getMySessions().size() + " " + installer.getSessionInfo(first).getProgress());
            session.commit(to(first));
        }
        say("installed", heard());
        say("gone", installer.getSessionInfo(first) == null);

        int second = create();
        try (PackageInstaller.Session session = installer.openSession(second)) {
            write(session, "one", "x");
            session.commit(to(second));
        }
        say("cancelled", heard());

        int third = create();
        try (PackageInstaller.Session session = installer.openSession(third)) {
            OutputStream out = session.openWrite("one", 0, -1);
            out.write(1);
            try {
                session.commit(to(third));
                say("still_open", "committed");
            } catch (SecurityException e) {
                say("still_open", e.getMessage());
            }
            out.close();
            session.commit(to(third));
            try {
                session.openWrite("one", 0, -1);
                say("sealed", "written");
            } catch (SecurityException e) {
                say("sealed", "refused");
            }
        }
        say("not_whole", heard());

        int fourth = create();
        installer.abandonSession(fourth);
        say("abandoned", installer.getMySessions().size());
        Thread.sleep(1000);  // the callback comes on the main thread
        say("finished", finished);

        // The older way: a file, and nobody hears.
        final File file = new File(getFilesDir(), "older.apk");
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write("the older way".getBytes(StandardCharsets.UTF_8));
        }
        StrictMode.setVmPolicy(new StrictMode.VmPolicy.Builder().build());
        final Intent older = new Intent(Intent.ACTION_VIEW).setDataAndType(Uri.fromFile(file), "application/vnd.android.package-archive");
        say("resolves", getPackageManager().resolveActivity(older, 0) != null);
        runOnUiThread(new Runnable() {
            @Override public void run() {
                startActivity(older);
            }
        });
        Thread.sleep(5000);
    }
}
