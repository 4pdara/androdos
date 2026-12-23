// SPDX-License-Identifier: Apache-2.0
package com.androdos.processclient;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** What the PendingIntent the app registers with names; nobody sends it. */
public class PlainReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        ClientActivity.record("plain_receiver", "called");
    }
}
