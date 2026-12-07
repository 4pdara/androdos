// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.IBinder;
import android.service.gatekeeper.IGateKeeperService;

/**
 * Host side of {@code IGateKeeperService}
 * ({@code android.service.gatekeeper.IGateKeeperService}). AndroDos has no
 * lock screen credential (the Windows session is the lock; HostTrustManager
 * says the device is not secure), so there is no secure user ID: 0, as on a
 * device without a PIN, pattern or password. The original keystore client
 * (KeyStore2ParameterUtils) then refuses keys that need user authentication
 * with the device's own error ("Secure lock screen must be enabled ...").
 */
final class HostGateKeeper extends IGateKeeperService.Default {
    static final String SERVICE = "android.service.gatekeeper.IGateKeeperService";
    private final Binder binder = new Binder(IGateKeeperService.DESCRIPTOR);

    HostGateKeeper() {
        binder.attachInterface(this, IGateKeeperService.DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public long getSecureUserId(int userId) {
        HostLog.record("gatekeeper.getSecureUserId " + userId);
        return 0;
    }
}
