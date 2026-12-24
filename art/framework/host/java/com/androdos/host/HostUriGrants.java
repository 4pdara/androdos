// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IUriGrantsManager;
import android.content.Intent;
import android.content.UriPermission;
import android.content.pm.ParceledListSlice;
import android.net.Uri;
import android.os.Binder;
import android.os.IBinder;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * URI grants for the documents the app picked ({@link HostDocumentPicker}),
 * and the {@code uri_grants} service ({@code IUriGrantsManager}) through
 * which the app takes, lists and releases persistable grants. Only document
 * URIs of the host's shared-storage provider are ever granted; a grant the
 * app persisted survives restarts (as {@code /data/system/urigrants.xml} on
 * a device), in the app's own data. The AppContainer stays the boundary: all
 * of these documents are inside the app's own storage.
 *
 * <p>Also what this process gave another package of the device to open
 * (art/framework/SYSTEM-APPS.md "Processes of their own"): an address of a
 * provider of its own that allows it, with an intent or by
 * {@code grantUriPermission}. It is kept here, where the provider asks, until
 * it is taken back or the other process ends.
 */
final class HostUriGrants extends IUriGrantsManager.Default {
    static final String DESCRIPTOR = "android.app.IUriGrantsManager";
    private static final int ACCESS = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
    private static final Object LOCK = new Object();
    /** Granted URI -> mode (access bits, plus PERSISTABLE when the picker offered it). */
    private static final Map<String, Integer> granted = new LinkedHashMap<>();
    /** Persisted URI -> {mode, time}. */
    private static final Map<String, long[]> persisted = new LinkedHashMap<>();
    private static boolean loaded;
    /** Given to another UID: address -> mode (access bits, and PREFIX). */
    private static final Map<Integer, Map<Uri, Integer>> given = new java.util.HashMap<>();
    private final Binder binder = new Binder(DESCRIPTOR);

    HostUriGrants() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static File store() {
        return new File("/data/system/androdos-uri-grants");
    }

    private static void load() {
        if (loaded) {
            return;
        }
        loaded = true;
        try (java.io.BufferedReader reader = new java.io.BufferedReader(new java.io.InputStreamReader(
                new java.io.FileInputStream(store()), StandardCharsets.UTF_8))) {
            for (String line = reader.readLine(); line != null; line = reader.readLine()) {
                String[] parts = line.split(" ", 3);
                if (parts.length == 3 && authorized(Uri.parse(parts[2]))) {
                    long mode = Long.parseLong(parts[0]) & ACCESS;
                    persisted.put(parts[2], new long[] {mode, Long.parseLong(parts[1])});
                }
            }
        } catch (IOException | RuntimeException e) {
            // No grants persisted yet (or an unreadable record: none).
        }
    }

    private static void save() {
        File file = store();
        file.getParentFile().mkdirs();
        StringBuilder text = new StringBuilder();
        for (Map.Entry<String, long[]> e : persisted.entrySet()) {
            text.append(e.getValue()[0]).append(' ').append(e.getValue()[1]).append(' ').append(e.getKey()).append('\n');
        }
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(text.toString().getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            HostLog.record("uri_grants.save " + e);
        }
    }

    /** Only the host's own shared-storage documents can be granted. */
    private static boolean authorized(Uri uri) {
        return uri != null && HostDocumentsProvider.AUTHORITY.equals(uri.getAuthority());
    }

    /** The picker hands a document to the app with these flags. */
    static void grant(Uri uri, int flags) {
        if (!authorized(uri)) {
            return;
        }
        synchronized (LOCK) {
            granted.put(uri.toString(), flags & (ACCESS | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION));
        }
        HostLog.record("uri_grants.grant " + uri);
    }

    /** Whether the app holds a grant (or a persisted one) covering this URI. */
    static boolean holds(Uri uri) {
        if (!authorized(uri)) {
            return false;
        }
        String key = uri.toString();
        synchronized (LOCK) {
            load();
            return granted.containsKey(key) || persisted.containsKey(key);
        }
    }

    /** What an intent for another package gives with it (ActivityManager's grants of its data and clip). */
    static void give(Intent intent, int toUid) {
        if (intent == null || toUid == 0 || toUid == android.os.Process.myUid()) {
            return;
        }
        int mode = intent.getFlags() & (ACCESS | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
        if ((mode & ACCESS) != 0) {
            give(intent.getData(), mode, toUid);
        }
        android.content.ClipData clip = intent.getClipData();
        for (int i = 0; clip != null && i < clip.getItemCount(); i++) {
            if ((mode & ACCESS) != 0) {
                give(clip.getItemAt(i).getUri(), mode, toUid);
            }
        }
    }

    /** One address, when it is of a provider of this process that allows it. False: it is not this process's to give. */
    static boolean give(Uri uri, int mode, int toUid) {
        if (uri == null || !"content".equals(uri.getScheme())) {
            return false;
        }
        Uri plain = android.content.ContentProvider.getUriWithoutUserId(uri);
        android.content.pm.ProviderInfo info = HostActivityLauncher.packages().resolveContentProvider(plain.getAuthority(),
                android.content.pm.PackageManager.GET_URI_PERMISSION_PATTERNS, 0);
        if (info == null || HostPeer.elsewhere(info.packageName) != null || !allows(info, plain)) {
            HostLog.record("uri_grants.give refused authority=" + plain.getAuthority());
            return false;
        }
        synchronized (LOCK) {
            Map<Uri, Integer> of = given.get(toUid);
            if (of == null) {
                of = new LinkedHashMap<>();
                given.put(toUid, of);
            }
            Integer before = of.get(plain);
            of.put(plain, (before == null ? 0 : before) | mode & (ACCESS | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION));
        }
        HostLog.record("uri_grants.give authority=" + plain.getAuthority() + " uid=" + toUid);
        return true;
    }

    /** UriGrantsManagerService.checkGrantUriPermission's rule for the provider itself. */
    private static boolean allows(android.content.pm.ProviderInfo info, Uri uri) {
        if (!info.grantUriPermissions) {
            return false;
        }
        if (info.uriPermissionPatterns == null) {
            return true;
        }
        for (android.os.PatternMatcher pattern : info.uriPermissionPatterns) {
            if (pattern != null && uri.getPath() != null && pattern.match(uri.getPath())) {
                return true;
            }
        }
        return false;
    }

    /** {@code revokeUriPermission}: for one UID, or for all (0); the address and those below it. */
    static void takeBack(Uri uri, int mode, int fromUid) {
        Uri plain = android.content.ContentProvider.getUriWithoutUserId(uri);
        synchronized (LOCK) {
            for (Map.Entry<Integer, Map<Uri, Integer>> uid : given.entrySet()) {
                if (fromUid != 0 && fromUid != uid.getKey()) {
                    continue;
                }
                for (java.util.Iterator<Map.Entry<Uri, Integer>> all = uid.getValue().entrySet().iterator(); all.hasNext(); ) {
                    Map.Entry<Uri, Integer> grant = all.next();
                    if (grant.getKey().isPathPrefixMatch(plain)) {
                        grant.setValue(grant.getValue() & ~(mode & ACCESS));
                        if ((grant.getValue() & ACCESS) == 0) {
                            all.remove();
                        }
                    }
                }
            }
        }
    }

    /** The other process ended. */
    static void gone(int uid) {
        synchronized (LOCK) {
            given.remove(uid);
        }
    }

    /** Whether {@code uid} was given this address, for all of {@code mode}'s access. */
    static boolean gave(Uri uri, int uid, int mode) {
        int wanted = mode & ACCESS;
        if (uri == null || wanted == 0) {
            return false;
        }
        Uri plain = android.content.ContentProvider.getUriWithoutUserId(uri);
        int found = 0;
        synchronized (LOCK) {
            Map<Uri, Integer> of = given.get(uid);
            for (Map.Entry<Uri, Integer> grant : of == null ? java.util.Collections.<Map.Entry<Uri, Integer>>emptySet() : of.entrySet()) {
                if (grant.getKey().equals(plain) || (grant.getValue() & Intent.FLAG_GRANT_PREFIX_URI_PERMISSION) != 0
                        && plain.isPathPrefixMatch(grant.getKey())) {
                    found |= grant.getValue();
                }
            }
        }
        return (found & wanted) == wanted;
    }

    /** Whether {@code uid} was given anything of a provider: then it may open it, and the provider asks for each address. */
    static boolean gave(String authority, int uid) {
        synchronized (LOCK) {
            Map<Uri, Integer> of = given.get(uid);
            for (Uri uri : of == null ? java.util.Collections.<Uri>emptySet() : of.keySet()) {
                if (authority.equals(uri.getAuthority())) {
                    return true;
                }
            }
        }
        return false;
    }

    @Override
    public void takePersistableUriPermission(Uri uri, int modeFlags, String toPackage, int userId) {
        String key = uri == null ? null : uri.toString();
        synchronized (LOCK) {
            load();
            Integer mode = key == null ? null : granted.get(key);
            if (mode == null || (mode & Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION) == 0) {
                throw new SecurityException("No persistable permission grants found for UID for URI " + uri);
            }
            long[] current = persisted.get(key);
            long bits = (current != null ? current[0] : 0) | (modeFlags & mode & ACCESS);
            persisted.put(key, new long[] {bits, System.currentTimeMillis()});
            save();
        }
        HostLog.record("uri_grants.take " + uri);
    }

    @Override
    public void releasePersistableUriPermission(Uri uri, int modeFlags, String toPackage, int userId) {
        synchronized (LOCK) {
            load();
            if (uri != null && persisted.remove(uri.toString()) != null) {
                save();
            }
        }
    }

    @Override
    public ParceledListSlice getUriPermissions(String packageName, boolean incoming, boolean persistedOnly) {
        List<UriPermission> result = new ArrayList<>();
        synchronized (LOCK) {
            load();
            if (incoming) {
                for (Map.Entry<String, long[]> e : persisted.entrySet()) {
                    result.add(new UriPermission(Uri.parse(e.getKey()), (int) e.getValue()[0], e.getValue()[1]));
                }
            }
        }
        return new ParceledListSlice<>(result);
    }

    @Override
    public ParceledListSlice getGrantedUriPermissions(String packageName, int userId) {
        return getUriPermissions(packageName, true, true);
    }
}
