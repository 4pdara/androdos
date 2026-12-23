// SPDX-License-Identifier: Apache-2.0
package com.androdos.processclient;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

public class PushReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent.hasExtra("registration")) {
            ClientActivity.record("push_registration", intent.getStringExtra("registration"));
        } else {
            ClientActivity.record("push_message", intent.getStringExtra("message"));
            ClientActivity.pushed();
        }
    }
}
