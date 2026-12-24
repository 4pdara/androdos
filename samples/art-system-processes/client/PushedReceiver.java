// SPDX-License-Identifier: Apache-2.0
package com.androdos.processclient;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.os.Process;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

/** A message that comes also when the app does not run: written down, with what the app is then, and one of them shown. */
public class PushedReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        String message = intent.getStringExtra("message");
        String line = message + "=" + Process.myPid() + " activity=" + ClientActivity.opened() + "\n";
        try (FileOutputStream out = new FileOutputStream(new File(context.getFilesDir(), "woken.txt"), true)) {
            out.write(line.getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            throw new RuntimeException(e);
        }
        if ("notify".equals(message)) {
            NotificationManager manager = context.getSystemService(NotificationManager.class);
            manager.createNotificationChannel(new NotificationChannel("messages", "Messages", NotificationManager.IMPORTANCE_DEFAULT));
            manager.notify(1, new Notification.Builder(context, "messages").setSmallIcon(android.R.drawable.ic_dialog_email)
                    .setContentTitle("A message").setContentText("It came while the app was closed").build());
        }
    }
}
