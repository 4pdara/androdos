// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.content.pm.PackageManager;
import android.content.pm.PackageParser;
import android.content.pm.PermissionInfo;
import android.net.Uri;
import android.os.Build;

import java.util.HashSet;
import java.util.Map;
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
 * it, so all-files access and the photo and video permissions reach only what
 * the app owns. Also every permission the platform defines as normal
 * (ACCESS_NETWORK_STATE, WAKE_LOCK, VIBRATE, FOREGROUND_SERVICE...): a device
 * grants those at installation, apps never ask about them, and libraries stop
 * or throw without them. RECORD_AUDIO, the two
 * location permissions, CAMERA and the three Bluetooth ones of Android 12, when
 * requested in the manifest, are the
 * Windows user's decision for this app ({@link HostDeviceAccess}). There is one
 * decision for location: an app that requests only the coarse permission holds
 * only that one. POST_NOTIFICATIONS is the user's decision too
 * ({@link HostNotifications}). READ_CALENDAR and WRITE_CALENDAR are held from
 * the app's first request on: the calendars behind them are its own
 * ({@link HostCalendar}). Every other
 * runtime permission (contacts, calls, messages...) is denied until the host
 * implements what it guards, and what only the system's own apps get is denied;
 * the Windows AppContainer stays the real boundary either way. URI permissions hold
 * for the app's own providers and for the shared-storage documents it picked
 * ({@link HostUriGrants}).
 *
 * <p>An app for API 22 or older ({@link #beforeRuntimePermissions}) was given
 * at installation everything it requests that is normal or dangerous, and
 * neither checks nor asks later, so it holds those here too. That opens
 * nothing: what the host does not implement stays absent, and a device is
 * asked about when the app first uses it ({@link HostDeviceAccess#use}).
 *
 * <p>An app also holds the permissions it defines itself and requests (as a
 * messaging app does, so that only it gets its push messages).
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
        POLICY.add(Manifest.permission.READ_MEDIA_IMAGES);
        POLICY.add(Manifest.permission.READ_MEDIA_VIDEO);
        POLICY.add(Manifest.permission.READ_MEDIA_AUDIO);
        POLICY.add(Manifest.permission.READ_MEDIA_VISUAL_USER_SELECTED);
        POLICY.add(Manifest.permission.ACCESS_MEDIA_LOCATION);
        // A normal permission, granted at install on Android; whether the app
        // reaches the network is the AppContainer's internetClient capability,
        // which the installer grants with it.
        POLICY.add(Manifest.permission.INTERNET);
    }
    private static final Object LOCK = new Object();
    private static final Set<String> granted = new HashSet<>();
    /** What the manifest requests of the calendar's two, which the app holds once it asked ({@link HostCalendar}). */
    private static final Set<String> calendar = new HashSet<>();
    /** What the manifest requests of the devices the user decides about. */
    private static final Set<String> devices = new HashSet<>();
    private static final Set<String> authorities = new HashSet<>();
    private static int uid = -1;
    private static String packageName;
    private static boolean old;
    private static boolean notifications;
    private static boolean installs;

    private HostPermissions() {}

    static void install(PackageParser.Package parsed, int appUid) {
        synchronized (LOCK) {
            uid = appUid;
            packageName = parsed.packageName;
            old = parsed.applicationInfo.targetSdkVersion < Build.VERSION_CODES.M;
            // An app made before Android 13 has it without requesting it.
            notifications = parsed.requestedPermissions.contains(HostNotifications.PERMISSION)
                    || parsed.applicationInfo.targetSdkVersion < Build.VERSION_CODES.TIRAMISU;
            installs = parsed.requestedPermissions.contains(Manifest.permission.REQUEST_INSTALL_PACKAGES);
            granted.clear();
            devices.clear();
            calendar.clear();
            authorities.clear();
            Map<String, Integer> levels = HostSystemApps.platformLevels();
            Set<String> own = new HashSet<>();
            for (PackageParser.Permission p : parsed.permissions) {
                own.add(p.info.name);  // it is signed like itself, whatever the level
            }
            for (String permission : parsed.requestedPermissions) {
                if (HostDeviceAccess.device(permission) != null) {
                    devices.add(permission);
                } else if (POLICY.contains(permission) || own.contains(permission) && HostSystemApps.level(permission) == null || HostSystemApps.grantsClient(permission, parsed) || installed(levels.get(permission), old)) {
                    granted.add(permission);
                } else if (HostCalendar.guards(permission)) {
                    calendar.add(permission);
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
        for (String permission : parsed.requestedPermissions) {
            String device = HostDeviceAccess.device(permission);
            if (device != null) {
                HostDeviceAccess.check(device);  // known before the app's first question occupies the engine
            }
        }
    }

    /** Whether the platform gives an app this permission at installation; one before runtime permissions also got the dangerous ones. */
    private static boolean installed(Integer level, boolean old) {
        if (level == null) {
            return false;
        }
        int base = level & PermissionInfo.PROTECTION_MASK_BASE;
        return base == PermissionInfo.PROTECTION_NORMAL
                || old && (base == PermissionInfo.PROTECTION_DANGEROUS || (level & PermissionInfo.PROTECTION_FLAG_PRE23) != 0);
    }

    /** An app for API 22 or older: it holds what it requests and never asks. */
    static boolean beforeRuntimePermissions() {
        synchronized (LOCK) {
            return old;
        }
    }

    /** The device behind a permission the app's manifest requests, or null. */
    static String device(String permission, int callerUid) {
        synchronized (LOCK) {
            return permission != null && callerUid == uid && devices.contains(permission) ? HostDeviceAccess.device(permission) : null;
        }
    }

    /** Whether this is a calendar permission the app's manifest requests and that it holds from its first request on. */
    static boolean calendar(String permission, int callerUid) {
        synchronized (LOCK) {
            return callerUid == uid && calendar.contains(permission);
        }
    }

    /** Whether this is the app's permission to show notifications, which the user decides about. */
    static boolean notifications(String permission, int callerUid) {
        synchronized (LOCK) {
            return notifications && callerUid == uid && HostNotifications.PERMISSION.equals(permission);
        }
    }

    /** The requested permissions the app holds now (PackageInfo's REQUESTED_PERMISSION_GRANTED). */
    static Set<String> held() {
        Set<String> result;
        Set<String> decided;
        int own;
        synchronized (LOCK) {
            result = new HashSet<>(granted);
            decided = new HashSet<>(devices);
            decided.addAll(calendar);
            own = uid;
        }
        decided.add(HostNotifications.PERMISSION);
        for (String permission : decided) {
            if (holds(permission, own)) {
                result.add(permission);
            }
        }
        return result;
    }

    static boolean holds(String permission, int callerUid) {
        synchronized (LOCK) {
            if (permission != null && callerUid == uid && granted.contains(permission)) {
                return true;
            }
        }
        if (notifications(permission, callerUid)) {
            return HostNotifications.enabled();
        }
        if (calendar(permission, callerUid) && HostCalendar.granted(permission)) {
            return true;
        }
        String device = device(permission, callerUid);
        if (device != null) {
            return beforeRuntimePermissions() || HostDeviceAccess.ALLOWED.equals(HostDeviceAccess.check(device));
        }
        if (permission == null) {
            return false;
        }
        if (callerUid == android.os.Process.SYSTEM_UID && HostRemote.user() != 0) {
            return true;  // the account manager's calls to an authenticator (HostAccounts), the only ones with this identity
        }
        return HostSystemApps.holds(callerUid, permission) || HostClients.holds(callerUid, permission);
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
        HostPackage system = owner == -1 && pkg != null ? HostPackageManager.other(pkg) : null;
        return check(permission, system != null ? system.uid : owner);
    }

    static int checkUri(Uri uri, int callerUid, int mode) {
        if (HostUriGrants.gave(uri, callerUid, mode)) {
            return PackageManager.PERMISSION_GRANTED;
        }
        synchronized (LOCK) {
            return uri != null && callerUid == uid && (authorities.contains(uri.getAuthority()) || HostUriGrants.holds(uri))
                    ? PackageManager.PERMISSION_GRANTED : PackageManager.PERMISSION_DENIED;
        }
    }

    /** Whether every app that requests it holds a permission. */
    static boolean always(String permission) {
        return POLICY.contains(permission);
    }

    /**
     * Whether the app's manifest says that it installs others. No app of a user holds that permission itself: its level is
     * signature, and on Android an app op, which the user allows, stands for it. Here AndroDos asks at each installation.
     */
    static boolean requestsInstalls() {
        synchronized (LOCK) {
            return installs;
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
