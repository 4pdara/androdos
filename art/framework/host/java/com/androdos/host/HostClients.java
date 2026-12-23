// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.PackageParser;
import android.content.pm.PermissionInfo;
import android.os.Build;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.TreeSet;

/**
 * The apps of the device, as a system app's process sees them
 * (art/framework/SYSTEM-APPS.md "Processes of their own"): the engine names
 * each with its UID and keeps its APKs, which the app itself cannot change, at
 * {@code /data/app/<id>-<number>}. The original PackageParser reads them here, so what a
 * system app learns about its caller (package, signature, permissions) is never
 * what the caller says. Empty in an app's own process.
 */
final class HostClients {
    /** One app. */
    static final class Client extends HostPackage {
        final String id;

        Client(PackageParser.Package parsed, int uid, String id) {
            super(parsed, uid, "/data/user/0/" + id);
            this.id = id;
        }

        @Override
        ApplicationInfo place(ApplicationInfo generated) {
            if (generated == null) {
                return null;
            }
            ApplicationInfo ai = new ApplicationInfo(generated);
            ai.uid = uid;
            ai.flags |= ApplicationInfo.FLAG_INSTALLED;
            ai.sourceDir = parsed.baseCodePath;
            ai.publicSourceDir = parsed.baseCodePath;
            ai.dataDir = dataDir;
            ai.credentialProtectedDataDir = dataDir;
            ai.deviceProtectedDataDir = dataDir;
            ai.nativeLibraryDir = dataDir + "/lib";
            if (ai.processName == null) {
                ai.processName = packageName;
            }
            return ai;
        }

        @Override
        Set<String> grants() {
            Set<String> grants = new TreeSet<>();
            for (String permission : parsed.requestedPermissions) {
                if (permitted(this, permission)) {
                    grants.add(permission);
                }
            }
            return grants;
        }

        @Override
        void present(PackageInfo info, long flags) {}

        private boolean certified;

        /** Its signers, every byte of its APKs verified; null when they do not verify. */
        synchronized PackageParser.SigningDetails signers() {
            if (!certified && parsed.mSigningDetails == PackageParser.SigningDetails.UNKNOWN) {
                try {
                    PackageParser.collectCertificates(parsed, false);
                } catch (PackageParser.PackageParserException | RuntimeException e) {
                    System.err.println("ANDRODOS_CLIENT_CERTIFICATES " + packageName + " " + e.getMessage());
                }
            }
            certified = true;
            return parsed.mSigningDetails == PackageParser.SigningDetails.UNKNOWN ? null : parsed.mSigningDetails;
        }

        @Override
        PackageInfo packageInfo(long flags) {
            if ((flags & (PackageManager.GET_SIGNATURES | PackageManager.GET_SIGNING_CERTIFICATES)) != 0) {
                signers();
            }
            return super.packageInfo(flags);
        }
    }

    private static final Object LOCK = new Object();
    private static final Map<Integer, String> names = new TreeMap<>();
    private static final Map<Integer, String> folders = new HashMap<>();
    private static final Map<Integer, Client> clients = new HashMap<>();
    private static final Set<Integer> unusable = new TreeSet<>();

    private HostClients() {}

    /** An app, or one whose APKs changed: they are in another folder then. */
    static void add(int uid, String id, String folder) {
        synchronized (LOCK) {
            names.put(uid, id);
            folders.put(uid, folder);
            unusable.remove(uid);
            clients.remove(uid);
        }
    }

    static Client forUid(int uid) {
        String id;
        String folder;
        synchronized (LOCK) {
            Client known = clients.get(uid);
            if (known != null || !names.containsKey(uid) || unusable.contains(uid)) {
                return known;
            }
            id = names.get(uid);
            folder = folders.get(uid);
        }
        Client client = null;
        try {
            client = new Client(HostPackageInstaller.install("/data/app/" + folder + "/base.apk").parsed, uid, id);
        } catch (PackageParser.PackageParserException | RuntimeException e) {
            HostLog.record("clients " + id + " " + e.getMessage());
        }
        synchronized (LOCK) {
            if (!folder.equals(folders.get(uid))) {
                return clients.get(uid);  // another APK meanwhile; whoever asks again reads it
            }
            if (client == null || HostSystemApps.find(client.packageName) != null
                    || client.packageName.equals(HostPermissions.packageName())) {
                unusable.add(uid);  // no APK there, or one with a system app's name
                return null;
            }
            if (!clients.containsKey(uid)) {
                clients.put(uid, client);
            }
            return clients.get(uid);
        }
    }

    static List<Client> all() {
        List<Integer> uids;
        synchronized (LOCK) {
            uids = new ArrayList<>(names.keySet());
        }
        List<Client> list = new ArrayList<>();
        for (int uid : uids) {
            Client client = forUid(uid);
            if (client != null) {
                list.add(client);
            }
        }
        return list;
    }

    static Client find(String packageName) {
        for (Client client : all()) {
            if (client.packageName.equals(packageName)) {
                return client;
            }
        }
        return null;
    }

    static boolean holds(int uid, String permission) {
        Client client = forUid(uid);
        return client != null && client.parsed.requestedPermissions.contains(permission) && permitted(client, permission);
    }

    /** What the app itself is told it holds (HostPermissions), decided here from its APK and the engine's records. */
    private static boolean permitted(Client client, String permission) {
        String device = HostDeviceAccess.device(permission);
        boolean old = client.parsed.applicationInfo.targetSdkVersion < Build.VERSION_CODES.M;
        if (device != null) {
            return "allowed".equals(HostRemote.ask("device " + client.uid + " " + device));
        }
        if (HostPermissions.always(permission)) {
            return true;
        }
        Integer level = HostSystemApps.level(permission);
        if (level == null) {
            for (PackageParser.Permission own : client.parsed.permissions) {
                if (own.info.name.equals(permission)) {
                    return true;  // its own, signed like itself
                }
            }
            return false;
        }
        int base = level & PermissionInfo.PROTECTION_MASK_BASE;
        if (base == PermissionInfo.PROTECTION_NORMAL) {
            return true;
        }
        if (base == PermissionInfo.PROTECTION_DANGEROUS) {
            return old;
        }
        return base == PermissionInfo.PROTECTION_SIGNATURE && HostSystemApps.definedAlike(permission, client.signers());
    }
}
