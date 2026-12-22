// SPDX-License-Identifier: Apache-2.0
package com.androdos.pushfixture;

import android.app.Service;
import android.content.Intent;
import android.os.IBinder;

/** Not exported: an app's bind must be refused. */
public class HiddenService extends Service {
    @Override
    public IBinder onBind(Intent intent) {
        return new android.os.Binder();
    }
}
