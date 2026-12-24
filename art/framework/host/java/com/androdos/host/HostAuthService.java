// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.content.pm.PackageManager;
import android.hardware.biometrics.BiometricAuthenticator;
import android.hardware.biometrics.BiometricConstants;
import android.hardware.biometrics.BiometricManager;
import android.hardware.biometrics.BiometricPrompt;
import android.hardware.biometrics.IAuthService;
import android.hardware.biometrics.IBiometricServiceReceiver;
import android.hardware.biometrics.PromptInfo;
import android.hardware.biometrics.SensorPropertiesInternal;
import android.os.Binder;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.RemoteException;

import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code IAuthService} ({@code auth}), behind BiometricManager
 * and BiometricPrompt: Windows Hello (art/framework/HELLO-HOST.md) as a weak
 * (class 2) biometric. It tells that the PC's user is there and unlocks no
 * key, so an app that asks for a strong biometric, or for a key's operation,
 * hears that there is none, as on a phone with a class 2 sensor. There is no
 * lock screen credential. Keys that require authentication for every use are
 * refused by the original keystore client ("At least one biometric must be
 * enrolled ...").
 */
final class HostAuthService extends IAuthService.Default {
    static final String SERVICE = "auth";
    private static final int STRENGTH = BiometricManager.Authenticators.BIOMETRIC_MIN_STRENGTH;
    private final Binder binder = new Binder(IAuthService.DESCRIPTOR);
    private final Object lock = new Object();
    private Handler questions;
    private long last;

    HostAuthService() {
        binder.attachInterface(this, IAuthService.DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    /** As on Android: a sensor of a class serves whoever accepts that class or a weaker one. Nothing said means the weak one. */
    private static boolean weak(int authenticators) {
        int strength = authenticators == 0 ? BiometricManager.Authenticators.BIOMETRIC_WEAK : authenticators & STRENGTH;
        return (strength & BiometricManager.Authenticators.BIOMETRIC_WEAK) == BiometricManager.Authenticators.BIOMETRIC_WEAK;
    }

    private static int status(int authenticators, String state) {
        if (weak(authenticators) && "ready".equals(state)) {
            return BiometricManager.BIOMETRIC_SUCCESS;
        }
        if ((authenticators & BiometricManager.Authenticators.DEVICE_CREDENTIAL) != 0) {
            return BiometricManager.BIOMETRIC_ERROR_NONE_ENROLLED;  // a device credential could exist but none is set
        }
        return weak(authenticators) && "unset".equals(state) ? BiometricManager.BIOMETRIC_ERROR_NONE_ENROLLED
                : weak(authenticators) && "busy".equals(state) ? BiometricManager.BIOMETRIC_ERROR_HW_UNAVAILABLE
                : BiometricManager.BIOMETRIC_ERROR_NO_HARDWARE;
    }

    @Override
    public int canAuthenticate(String opPackageName, int userId, int authenticators) {
        int answer = status(authenticators, weak(authenticators) ? HostHello.state() : "none");
        HostLog.record("auth.canAuthenticate " + authenticators + " " + answer);
        return answer;
    }

    private static void enforce() {
        String own = HostPermissions.packageName();
        if (HostPermissions.checkPackage(own, Manifest.permission.USE_BIOMETRIC) != PackageManager.PERMISSION_GRANTED
                && HostPermissions.checkPackage(own, Manifest.permission.USE_FINGERPRINT) != PackageManager.PERMISSION_GRANTED) {
            throw new SecurityException("Must have USE_BIOMETRIC permission");
        }
    }

    private static void error(IBiometricServiceReceiver receiver, int error) throws RemoteException {
        receiver.onError(BiometricAuthenticator.TYPE_NONE, error, 0);
    }

    private static void answer(IBiometricServiceReceiver receiver, String result) {
        HostLog.record("auth.answer " + result);
        try {
            switch (result) {
                case "verified":
                    receiver.onAuthenticationSucceeded(BiometricPrompt.AUTHENTICATION_RESULT_TYPE_BIOMETRIC);
                    break;
                case "canceled":
                    error(receiver, BiometricConstants.BIOMETRIC_ERROR_USER_CANCELED);
                    break;
                case "ended":  // by the app
                    error(receiver, BiometricConstants.BIOMETRIC_ERROR_CANCELED);
                    break;
                case "locked":
                    error(receiver, BiometricConstants.BIOMETRIC_ERROR_LOCKOUT);
                    break;
                case "unset":
                    error(receiver, BiometricConstants.BIOMETRIC_ERROR_NO_BIOMETRICS);
                    break;
                case "busy":
                    error(receiver, BiometricConstants.BIOMETRIC_ERROR_HW_UNAVAILABLE);
                    break;
                default:
                    error(receiver, BiometricConstants.BIOMETRIC_ERROR_HW_NOT_PRESENT);
            }
        } catch (RemoteException e) {
            HostLog.record("auth.answer " + e);
        }
    }

    /** Where the engine is asked: never on the app's own thread, which may wait for nothing here. */
    private Handler questions() {
        synchronized (lock) {
            if (questions == null) {
                HandlerThread thread = new HandlerThread("androdos-auth");
                thread.start();
                questions = new Handler(thread.getLooper());
            }
            return questions;
        }
    }

    private final java.util.Set<Long> ended = java.util.Collections.synchronizedSet(new java.util.HashSet<Long>());

    @Override
    public long authenticate(IBinder token, long operationId, int userId, final IBiometricServiceReceiver receiver, String opPackageName,
            PromptInfo info) {
        enforce();
        final long number;
        synchronized (lock) {
            number = ++last;
        }
        final int authenticators = info.getAuthenticators();
        final String title = info.getTitle() == null ? "" : info.getTitle().toString();
        final boolean key = operationId != 0;
        HostLog.record("auth.authenticate " + authenticators + (key ? " key" : ""));
        questions().post(new Runnable() {
            @Override public void run() {
                String state = key || !weak(authenticators) ? "none" : HostHello.state();
                if (!"ready".equals(state)) {
                    answer(receiver, state);
                } else if (HostTask.inBack() || ended.contains(number)) {
                    answer(receiver, "ended");  // as on Android, only the app the user is in
                } else {
                    HostHello.ask(number, title, new HostHello.Answer() {
                        @Override public void answered(String result) {
                            answer(receiver, "canceled".equals(result) && ended.remove(number) ? "ended" : result);
                        }
                    });
                }
            }
        });
        return number;
    }

    @Override
    public void cancelAuthentication(IBinder token, String opPackageName, final long requestId) {
        ended.add(requestId);
        questions().post(new Runnable() {
            @Override public void run() {
                HostHello.cancel(requestId);
            }
        });
    }

    @Override
    public boolean hasEnrolledBiometrics(int userId, String opPackageName) {
        return "ready".equals(HostHello.state());
    }

    /** None: no key can be bound to Windows Hello. */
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
