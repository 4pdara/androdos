// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.IPackageInstaller;
import android.content.pm.IPackageInstallerCallback;
import android.content.pm.IPackageInstallerSession;
import android.content.pm.PackageInstaller;
import android.content.pm.ParceledListSlice;
import android.os.Binder;
import android.os.IBinder;

import java.util.Collections;

/**
 * Host side of {@code IPackageInstaller} (PackageManager.getPackageInstaller):
 * apps are installed in AndroDos' own window, not by other apps, so there are
 * no sessions and a new one is refused as on a device whose user may not
 * install apps.
 */
final class HostInstallSessions extends IPackageInstaller.Default {
    static final String DESCRIPTOR = "android.content.pm.IPackageInstaller";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostInstallSessions() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public int createSession(PackageInstaller.SessionParams params, String installerPackageName, String installerAttributionTag, int userId) {
        HostLog.record("installer.createSession refused");
        throw new SecurityException("User restriction prevents installing");
    }

    @Override
    public IPackageInstallerSession openSession(int sessionId) {
        throw new SecurityException("Caller has no access to session " + sessionId);
    }

    @Override
    public void abandonSession(int sessionId) {
        throw new SecurityException("Caller has no access to session " + sessionId);
    }

    @Override
    public ParceledListSlice getAllSessions(int userId) {
        return new ParceledListSlice<>(Collections.<PackageInstaller.SessionInfo>emptyList());
    }

    @Override
    public ParceledListSlice getMySessions(String installerPackageName, int userId) {
        return getAllSessions(userId);
    }

    @Override
    public ParceledListSlice getStagedSessions() {
        return getAllSessions(0);
    }

    // No session ever changes.
    @Override
    public void registerCallback(IPackageInstallerCallback callback, int userId) {}

    @Override
    public void unregisterCallback(IPackageInstallerCallback callback) {}
}
