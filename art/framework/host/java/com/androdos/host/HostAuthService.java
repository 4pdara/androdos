// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.hardware.biometrics.BiometricManager;
import android.hardware.biometrics.IAuthService;
import android.hardware.biometrics.SensorPropertiesInternal;
import android.os.Binder;
import android.os.IBinder;

import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code IAuthService} ({@code auth}), behind BiometricManager.
 * There is no biometric sensor and no lock screen credential: nothing can
 * authenticate the user, as on a device without biometric hardware and
 * without a PIN. Keys that require authentication for every use are then
 * refused by the original keystore client ("At least one biometric must be
 * enrolled ...").
 */
final class HostAuthService extends IAuthService.Default {
    static final String SERVICE = "auth";
    private final Binder binder = new Binder(IAuthService.DESCRIPTOR);

    HostAuthService() {
        binder.attachInterface(this, IAuthService.DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public int canAuthenticate(String opPackageName, int userId, int authenticators) {
        HostLog.record("auth.canAuthenticate " + authenticators);
        // A device credential could exist but none is set; there is no biometric hardware.
        return (authenticators & BiometricManager.Authenticators.DEVICE_CREDENTIAL) != 0
                ? BiometricManager.BIOMETRIC_ERROR_NONE_ENROLLED
                : BiometricManager.BIOMETRIC_ERROR_NO_HARDWARE;
    }

    @Override
    public boolean hasEnrolledBiometrics(int userId, String opPackageName) {
        return false;
    }

    @Override
    public long[] getAuthenticatorIds(int userId) {
        HostLog.record("auth.getAuthenticatorIds " + userId);
        return new long[0];
    }

    @Override
    public List<SensorPropertiesInternal> getSensorProperties(String opPackageName) {
        return new ArrayList<SensorPropertiesInternal>();
    }

    @Override
    public long getLastAuthenticationTime(int userId, int authenticators) {
        return BiometricManager.BIOMETRIC_NO_AUTHENTICATION;
    }
}
