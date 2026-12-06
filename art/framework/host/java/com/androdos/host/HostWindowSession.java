// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.IBinder;
import android.view.IWindowSession;

/**
 * A window session (A1 step 5). On a device the session adds the window to the
 * display and returns a Surface. Until A2 presents frames in a Windows window,
 * every call is recorded and keeps the AIDL default result, so the window is
 * reported as not drawn; HostLog shows exactly which calls the app made.
 */
final class HostWindowSession extends IWindowSession.Default {
    static final String DESCRIPTOR = "android.view.IWindowSession";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostWindowSession() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }
}
