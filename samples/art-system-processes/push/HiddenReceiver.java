// SPDX-License-Identifier: Apache-2.0
package com.androdos.pushfixture;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** Not exported: counts what reached it all the same (nothing may). */
public class HiddenReceiver extends BroadcastReceiver {
    static int count;

    @Override
    public void onReceive(Context context, Intent intent) {
        count++;
    }
}
