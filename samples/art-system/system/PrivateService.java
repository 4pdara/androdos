// SPDX-License-Identifier: Apache-2.0
package com.androdos.systemfixture;

import android.app.Service;
import android.content.Intent;
import android.os.Binder;
import android.os.IBinder;

// Not exported: another package may not bind to it (art/framework/SYSTEM-APPS.md).
public class PrivateService extends Service {
    @Override
    public IBinder onBind(Intent intent) {
        return new Binder();
    }
}
