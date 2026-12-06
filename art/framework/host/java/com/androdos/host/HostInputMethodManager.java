// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.IBinder;

import com.android.internal.inputmethod.IInputMethodClient;
import com.android.internal.inputmethod.IRemoteInputConnection;
import com.android.internal.view.IInputMethodManager;

/**
 * Host side of {@code IInputMethodManager} ({@code input_method}). The app's
 * InputMethodManager registers itself as a client when its first window is
 * created. AndroDos has no input method yet: Windows keyboard and IME text
 * (including Hebrew) reach the app in A2. Clients are recorded; every other
 * call keeps the AIDL default result (no IME, nothing shown).
 */
final class HostInputMethodManager extends IInputMethodManager.Default {
    static final String DESCRIPTOR = "com.android.internal.view.IInputMethodManager";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostInputMethodManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public void addClient(IInputMethodClient client, IRemoteInputConnection inputConnection, int displayId) {
        HostLog.record("input_method.addClient " + displayId);
    }
}
