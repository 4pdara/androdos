// SPDX-License-Identifier: Apache-2.0
package com.androdos.accountfixture;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** Counts the BOOT_COMPLETED broadcasts this process got: one, from the system, whatever an app sends. */
public class BootReceiver extends BroadcastReceiver {
    static int count;

    @Override
    public void onReceive(Context context, Intent intent) {
        count++;
    }
}
