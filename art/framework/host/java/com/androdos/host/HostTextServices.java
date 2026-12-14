// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.IBinder;

import com.android.internal.textservice.ITextServicesManager;

/**
 * Host side of {@code ITextServicesManager} ({@code textservices}), which
 * {@link android.view.textservice.TextServicesManager} needs: every TextView
 * that checks spelling asks it (120 "No service published for: textservices"
 * warnings in one Markor run). AndroDos installs no spell checker service, so
 * the answers are those of a device without one: no current or enabled spell
 * checker, spell checking off, and no session (the AIDL defaults).
 */
final class HostTextServices extends ITextServicesManager.Default {
    static final String DESCRIPTOR = "com.android.internal.textservice.ITextServicesManager";
    static final String SERVICE = "textservices";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostTextServices() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public boolean isSpellCheckerEnabled(int userId) {
        return false;
    }
}
