// SPDX-License-Identifier: Apache-2.0
package com.androdos.pushfixture;

import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Message;
import android.os.Messenger;
import android.os.Process;
import android.os.RemoteException;

import java.security.MessageDigest;

/**
 * Registrations: a started one (an intent with the app's PendingIntent), answered
 * by a broadcast, and a bound one (a Messenger). Who registers is the creator
 * of the PendingIntent, as Google's messaging service takes it.
 */
public class PushService extends Service {
    static final String SEND = "com.androdos.pushfixture.permission.SEND";
    static final int WHO = 1, END = 2, PUSH = 3;
    private final Handler handler = new Handler(Looper.getMainLooper()) {
        @Override
        public void handleMessage(Message message) {
            if (message.what == END) {
                Process.killProcess(Process.myPid());
                return;
            }
            Message answer = Message.obtain(null, message.what);
            Bundle data = new Bundle();
            if (message.what == WHO) {
                data.putString("who", describe(message.sendingUid));
                data.putString("settings", settings());
                data.putInt("pid", Process.myPid());
                data.putInt("uid", Process.myUid());
                data.putInt("hidden", HiddenReceiver.count);
            }
            answer.setData(data);
            try {
                message.replyTo.send(answer);
            } catch (RemoteException e) {
                stopSelf();
            }
        }
    };

    @Override
    public IBinder onBind(Intent intent) {
        return new Messenger(handler).getBinder();
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int id) {
        PendingIntent app = intent == null ? null : (PendingIntent) intent.getParcelableExtra("app");
        if (app != null) {
            final String target = app.getCreatorPackage();
            send(target, "com.androdos.pushfixture.REGISTRATION", "registration", "token for " + describe(app.getCreatorUid()));
            handler.postDelayed(new Runnable() {
                @Override
                public void run() {
                    send(target, "com.androdos.pushfixture.RECEIVE", "message", "pushed from pid " + Process.myPid());
                }
            }, 1000);
            String later = intent.getStringExtra("later");
            for (String each : later == null ? new String[0] : later.trim().split(" ")) {
                final String[] parts = each.split(":");
                handler.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        // As Google's messaging service delivers one: also to an app that does not run.
                        sendOrderedBroadcast(new Intent("com.google.android.c2dm.intent.RECEIVE").setPackage(target).putExtra("message", parts[0]), null);
                    }
                }, Long.parseLong(parts[1]) * 1000);
            }
        }
        return START_STICKY;
    }

    /** To the app only: its package is named, and it must hold the permission it defines for itself. */
    private void send(String target, String action, String key, String value) {
        sendBroadcast(new Intent(action).setPackage(target).putExtra(key, value), target + ".permission.RECEIVE");
    }

    /** What the platform says about a UID: its package and the digest of the certificate it is signed with. */
    private String describe(int uid) {
        String[] names = getPackageManager().getPackagesForUid(uid);
        if (names == null || names.length != 1) {
            return "unknown uid " + uid;
        }
        try {
            Signature[] signers = getPackageManager().getPackageInfo(names[0], PackageManager.GET_SIGNING_CERTIFICATES)
                    .signingInfo.getApkContentsSigners();
            StringBuilder hex = new StringBuilder();
            for (byte b : MessageDigest.getInstance("SHA-256").digest(signers[0].toByteArray())) {
                hex.append(String.format("%02x", b));
            }
            return names[0] + " " + uid + " " + hex;
        } catch (Exception e) {
            return names[0] + " " + e;
        }
    }

    /** From one system app's process to another's. */
    private String settings() {
        try (Cursor rows = getContentResolver().query(Uri.parse("content://com.androdos.settingsfixture/all"), null, null, null, null)) {
            StringBuilder text = new StringBuilder();
            while (rows != null && rows.moveToNext()) {
                text.append(rows.getString(0)).append(':').append(rows.getString(1)).append(';');
            }
            return text.toString();
        } catch (RuntimeException e) {
            return e.toString();
        }
    }
}
