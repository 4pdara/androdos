// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.content.pm.PackageManager;
import android.content.pm.PackageParser;
import android.net.Uri;

import java.util.HashSet;
import java.util.Set;

/**
 * The permission policy of the host (the answers {@code IActivityManager},
 * {@code IPackageManager} and {@code IAppOpsService} give). The generated AIDL
 * defaults return 0, which means GRANTED, so every check must come here.
 *
 * <p>Granted: INTERNET when requested (the engine's AppContainer capability
 * decides real network access), and the storage permissions the app
 * requests. Its "external
 * storage" is a directory inside its own AppContainer data
 * ({@link HostStorageManager}): no other app's or the user's files are behind
 * it, so all-files access reaches only what the app owns. Every other
 * permission is denied until the host implements what it guards; the Windows
 * AppContainer stays the real boundary either way. URI permissions hold
 * for the app's own providers and for the shared-storage documents it picked
 * ({@link HostUriGrants}).
 *
 * <p>With system apps ({@link HostSystemApps}, art/framework/SYSTEM-APPS.md):
 * the app also gets the normal permissions they define that it requests (as
 * an app gets GSF's READ_GSERVICES), and a system app's UID holds what its
 * installation granted (install-time, privileged allowlist, default grants).
 */
final class HostPermissions {
    private static final Set<String> POLICY = new HashSet<>();
    static {
        POLICY.add(Manifest.permission.READ_EXTERNAL_STORAGE);
        POLICY.add(Manifest.permission.WRITE_EXTERNAL_STORAGE);
        POLICY.add(Manifest.permission.MANAGE_EXTERNAL_STORAGE);
        // A normal permission, granted at install on Android; whether the app
        // reaches the network is the AppContainer's internetClient capability,
        // which the installer grants with it.
        POLICY.add(Manifest.permission.INTERNET);
    }
    private static final Object LOCK = new Object();
    private static final Set<String> granted = new HashSet<>();
    private static final Set<String> authorities = new HashSet<>();
    private static int uid = -1;
    private static String packageName;

    private HostPermissions() {}

    static void install(PackageParser.Package parsed, int appUid) {
        synchronized (LOCK) {
            uid = appUid;
            packageName = parsed.packageName;
            granted.clear();
            authorities.clear();
            for (String permission : parsed.requestedPermissions) {
                if (POLICY.contains(permission) || HostSystemApps.grantsClient(permission)) {
                    granted.add(permission);
                }
            }
            for (PackageParser.Provider p : parsed.providers) {
                if (p.info.authority != null) {
                    for (String a : p.info.authority.split(";")) {
                        authorities.add(a);
                    }
                }
            }
        }
    }

    static boolean holds(String permission, int callerUid) {
        synchronized (LOCK) {
            if (permission != null && callerUid == uid && granted.contains(permission)) {
                return true;
            }
        }
        return permission != null && HostSystemApps.holds(callerUid, permission);
    }

    static int check(String permission, int callerUid) {
        boolean result = holds(permission, callerUid);
        HostLog.record("permission " + permission + " uid=" + callerUid + " -> " + (result ? "granted" : "denied"));
        return result ? PackageManager.PERMISSION_GRANTED : PackageManager.PERMISSION_DENIED;
    }

    static int checkPackage(String pkg, String permission) {
        int owner;
        synchronized (LOCK) {
            owner = pkg != null && pkg.equals(packageName) ? uid : -1;
        }
        HostSystemApps.SystemApp system = owner == -1 ? HostSystemApps.find(pkg) : null;
        return check(permission, system != null ? system.uid : owner);
    }

    static int checkUri(Uri uri, int callerUid) {
        synchronized (LOCK) {
            return uri != null && callerUid == uid && (authorities.contains(uri.getAuthority()) || HostUriGrants.holds(uri))
                    ? PackageManager.PERMISSION_GRANTED : PackageManager.PERMISSION_DENIED;
        }
    }

    /** The app's package name. */
    static String packageName() {
        synchronized (LOCK) {
            return packageName;
        }
    }

    static boolean ownUid(int callerUid) {
        synchronized (LOCK) {
            return callerUid == uid;
        }
    }
}
