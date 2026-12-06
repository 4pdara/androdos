// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.INotificationManager;
import android.os.Binder;
import android.os.IBinder;

/**
 * Host side of {@code INotificationManager} ({@code notification}).
 * AndroDos does not show Android notifications yet (Windows notifications
 * are later work), so notifications are reported disabled for the app and
 * what it posts is recorded and dropped; other calls keep the AIDL defaults.
 */
final class HostNotificationManager extends INotificationManager.Default {
    static final String DESCRIPTOR = "android.app.INotificationManager";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostNotificationManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public boolean areNotificationsEnabled(String pkg) {
        HostLog.record("notification.areNotificationsEnabled " + pkg);
        return false;
    }

    @Override
    public boolean areNotificationsEnabledForPackage(String pkg, int uid) {
        return false;
    }
}
