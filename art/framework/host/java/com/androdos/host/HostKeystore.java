// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.hardware.security.keymint.ErrorCode;
import android.hardware.security.keymint.KeyParameter;
import android.hardware.security.keymint.SecurityLevel;
import android.hardware.security.keymint.Tag;
import android.os.Binder;
import android.os.IBinder;
import android.system.keystore2.Authorization;
import android.system.keystore2.Domain;
import android.system.keystore2.IKeystoreSecurityLevel;
import android.system.keystore2.IKeystoreService;
import android.system.keystore2.KeyDescriptor;
import android.system.keystore2.KeyEntryResponse;
import android.system.keystore2.KeyMetadata;
import android.system.keystore2.ResponseCode;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;

import javax.crypto.Cipher;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * Host side of keystore2 ({@code android.system.keystore2.IKeystoreService/default}),
 * which the original AndroidKeyStore provider ({@code android.security.keystore2})
 * reaches through {@code android.security.KeyStore2}. One keystore per app,
 * as on a device where an app sees only its own {@code Domain.APP} keys:
 * there are no SELinux namespaces, grants or other apps' keys here.
 *
 * <p>Keys are software keys (SecurityLevel SOFTWARE, never TEE or StrongBox):
 * the crypto runs in the app's process with the platform providers
 * (Conscrypt/BoringSSL), see {@link HostKeystoreSecurityLevel} and
 * {@link HostKeystoreOperation}. No attestation is made; an asymmetric key
 * gets a self-signed certificate.
 *
 * <p>Storage (art/framework/KEYSTORE-HOST.md): the app's own
 * {@code /data/misc/keystore} (the guest /data mount, inside the app's
 * AppContainer data). {@code androdos-keys.bin} holds every entry (alias,
 * characteristics, key material, certificates), encrypted as a whole with
 * AES-256-GCM under a random per-app master key; {@code androdos-master.key}
 * holds that master key protected by Windows DPAPI for the current user
 * ({@link HostKeystoreVault}). Key material is never written in clear; if
 * DPAPI fails, keys are not stored.
 */
final class HostKeystore extends IKeystoreService.Default {
    static final String SERVICE = "android.system.keystore2.IKeystoreService/default";
    private static final File DIRECTORY = new File("/data/misc/keystore");
    private static final String MASTER = "androdos-master.key";
    private static final String KEYS = "androdos-keys.bin";
    private static final byte[] MASTER_MAGIC = {'A', 'D', 'K', 'M', 1, 1, 0, 0}; // version 1, DPAPI
    private static final byte[] KEYS_MAGIC = {'A', 'D', 'K', 'S', 1, 1, 0, 0}; // version 1, AES-256-GCM
    private static final int PAYLOAD_VERSION = 1;

    /** One keystore entry: a key (with material) or a certificate-only entry. */
    static final class Entry {
        long id;
        String alias;
        long modified;
        int remainingUses = -1;
        KeyParameter[] characteristics = new KeyParameter[0];
        byte[] material;
        byte[] certificate;
        byte[] chain;
        /** The parsed JCA key (not stored). */
        java.security.Key key;

        boolean isKey() {
            return material != null;
        }

        int algorithm() {
            return (int) HostKeystoreParams.get(characteristics, Tag.ALGORITHM, -1);
        }
    }

    private final Binder binder = new Binder(IKeystoreService.DESCRIPTOR);
    private final byte[] entropy;
    private final HostKeystoreSecurityLevel level;
    // Made on first use: the providers the app process starts with may not
    // offer SecureRandom (the hosted profile, before Conscrypt loads), and
    // registering the keystore must not fail the app; only its use does.
    private final Object randomLock = new Object();
    private SecureRandom random;

    private SecureRandom random() {
        synchronized (randomLock) {
            if (random == null) {
                random = new SecureRandom();
            }
            return random;
        }
    }
    private final TreeMap<String, Entry> aliases = new TreeMap<String, Entry>();
    private final Map<Long, Entry> ids = new HashMap<Long, Entry>();
    private boolean loaded;
    private String unreadable;
    private byte[] master;

    HostKeystore(String packageName) {
        entropy = ("AndroDos keystore " + packageName).getBytes(StandardCharsets.UTF_8);
        level = new HostKeystoreSecurityLevel(this);
        binder.attachInterface(this, IKeystoreService.DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    // ----- IKeystoreService -----

    @Override
    public IKeystoreSecurityLevel getSecurityLevel(int securityLevel) {
        HostLog.record("keystore.getSecurityLevel " + securityLevel);
        // The software KeyMint answers for the default (TEE) level, as on an
        // emulator; its keys say SOFTWARE. There is no StrongBox.
        if (securityLevel == SecurityLevel.TRUSTED_ENVIRONMENT || securityLevel == SecurityLevel.SOFTWARE) {
            return level;
        }
        throw HostKeystoreParams.error(ErrorCode.HARDWARE_TYPE_UNAVAILABLE, "No such security level here");
    }

    @Override
    public KeyEntryResponse getKeyEntry(KeyDescriptor key) {
        synchronized (this) {
            Entry e = resolve(key);
            KeyEntryResponse response = new KeyEntryResponse();
            response.iSecurityLevel = e.isKey() ? level : null;
            response.metadata = metadata(e);
            return response;
        }
    }

    @Override
    public void updateSubcomponent(KeyDescriptor key, byte[] publicCert, byte[] certificateChain) {
        synchronized (this) {
            Entry e;
            try {
                e = resolve(key);
            } catch (android.os.ServiceSpecificException notFound) {
                if (notFound.errorCode != ResponseCode.KEY_NOT_FOUND || publicCert != null || certificateChain == null
                        || key.domain != Domain.APP) {
                    throw notFound;
                }
                // A certificate-only entry (KeyStore.setCertificateEntry).
                e = create(key);
            }
            if (e.isKey()) {
                e.certificate = publicCert;
            }
            e.chain = certificateChain;
            e.modified = System.currentTimeMillis();
            save();
            HostLog.record("keystore.updateSubcomponent " + e.alias);
        }
    }

    @Override
    public KeyDescriptor[] listEntries(int domain, long nspace) {
        return listEntriesBatched(domain, nspace, null);
    }

    @Override
    public KeyDescriptor[] listEntriesBatched(int domain, long nspace, String startingPastAlias) {
        synchronized (this) {
            checkListDomain(domain);
            load();
            List<KeyDescriptor> list = new ArrayList<KeyDescriptor>();
            Map<String, Entry> view = startingPastAlias == null ? aliases : aliases.tailMap(startingPastAlias, false);
            for (String alias : view.keySet()) {
                KeyDescriptor d = new KeyDescriptor();
                d.domain = Domain.APP;
                d.nspace = android.os.Process.myUid();
                d.alias = alias;
                list.add(d);
            }
            return list.toArray(new KeyDescriptor[0]);
        }
    }

    @Override
    public int getNumberOfEntries(int domain, long nspace) {
        synchronized (this) {
            checkListDomain(domain);
            load();
            return aliases.size();
        }
    }

    @Override
    public void deleteKey(KeyDescriptor key) {
        synchronized (this) {
            Entry e = resolve(key);
            remove(e);
            save();
            wipe(e);
            HostLog.record("keystore.delete " + e.alias);
        }
    }

    /** Grants share a key with another app; each AndroDos app has its own keystore. */
    @Override
    public KeyDescriptor grant(KeyDescriptor key, int granteeUid, int accessVector) {
        throw HostKeystoreParams.error(ResponseCode.PERMISSION_DENIED, "Keys cannot be granted to other apps here");
    }

    @Override
    public void ungrant(KeyDescriptor key, int granteeUid) {
        throw HostKeystoreParams.error(ResponseCode.PERMISSION_DENIED, "Keys cannot be granted to other apps here");
    }

    @Override
    public byte[] getSupplementaryAttestationInfo(int tag) {
        throw HostKeystoreParams.error(ResponseCode.INFO_NOT_AVAILABLE, "No attestation here");
    }

    @Override
    public int getInterfaceVersion() {
        return IKeystoreService.VERSION;
    }

    @Override
    public String getInterfaceHash() {
        return IKeystoreService.HASH;
    }

    // ----- Entries (for the security level) -----

    private static void checkListDomain(int domain) {
        if (domain == Domain.SELINUX) {
            throw HostKeystoreParams.error(ResponseCode.PERMISSION_DENIED, "No SELinux keystore namespace for apps");
        }
        if (domain != Domain.APP) {
            throw HostKeystoreParams.error(ResponseCode.INVALID_ARGUMENT, "Domain must be APP or SELINUX");
        }
    }

    /** The entry a descriptor names (APP alias or KEY_ID). Caller holds the lock. */
    Entry resolve(KeyDescriptor key) {
        if (key == null) {
            throw HostKeystoreParams.error(ResponseCode.INVALID_ARGUMENT, "No key descriptor");
        }
        load();
        Entry e;
        switch (key.domain) {
            case Domain.APP:
                if (key.alias == null) {
                    throw HostKeystoreParams.error(ResponseCode.INVALID_ARGUMENT, "No alias");
                }
                e = aliases.get(key.alias);
                break;
            case Domain.KEY_ID:
                e = ids.get(key.nspace);
                break;
            case Domain.SELINUX:
                throw HostKeystoreParams.error(ResponseCode.PERMISSION_DENIED, "No SELinux keystore namespace for apps");
            case Domain.GRANT:
                e = null;
                break;
            default:
                throw HostKeystoreParams.error(ResponseCode.INVALID_ARGUMENT, "Unsupported key domain " + key.domain);
        }
        if (e == null) {
            throw HostKeystoreParams.error(ResponseCode.KEY_NOT_FOUND, "Key not found");
        }
        return e;
    }

    /** A new entry for an APP alias (replacing the alias's old entry, as keystore2 rebinds). */
    private Entry create(KeyDescriptor key) {
        if (key == null || key.domain != Domain.APP || key.alias == null) {
            if (key != null && key.domain == Domain.SELINUX) {
                throw HostKeystoreParams.error(ResponseCode.PERMISSION_DENIED, "No SELinux keystore namespace for apps");
            }
            throw HostKeystoreParams.error(ResponseCode.INVALID_ARGUMENT, "Keys are stored by APP alias");
        }
        load();
        Entry old = aliases.get(key.alias);
        if (old != null) {
            remove(old);
        }
        Entry e = new Entry();
        do {
            e.id = random().nextLong() & Long.MAX_VALUE;
        } while (e.id == 0 || ids.containsKey(e.id));
        e.alias = key.alias;
        e.modified = System.currentTimeMillis();
        aliases.put(e.alias, e);
        ids.put(e.id, e);
        return e;
    }

    /** Stores a new key under the descriptor's alias and returns it. Caller holds the lock. */
    Entry store(KeyDescriptor key, KeyParameter[] characteristics, byte[] material, byte[] certificate,
            java.security.Key parsed) {
        load();
        Entry old = key == null || key.alias == null ? null : aliases.get(key.alias);
        Entry e = create(key);
        e.characteristics = characteristics;
        e.material = material;
        e.certificate = certificate;
        e.key = parsed;
        long limit = HostKeystoreParams.get(characteristics, Tag.USAGE_COUNT_LIMIT, -1);
        e.remainingUses = limit > 0 ? (int) limit : -1;
        try {
            save();
        } catch (RuntimeException failure) {
            remove(e);
            if (old != null) {
                aliases.put(old.alias, old);
                ids.put(old.id, old);
            }
            throw failure;
        }
        if (old != null) {
            wipe(old);
        }
        return e;
    }

    /** A finished operation used the key once (USAGE_COUNT_LIMIT keys are deleted when used up). */
    void used(long id) {
        synchronized (this) {
            Entry e = ids.get(id);
            if (e == null || e.remainingUses < 0) {
                return;
            }
            e.remainingUses--;
            if (e.remainingUses <= 0) {
                remove(e);
                wipe(e);
                HostLog.record("keystore.usedUp " + e.alias);
            }
            save();
        }
    }

    private void remove(Entry e) {
        aliases.remove(e.alias);
        ids.remove(e.id);
    }

    /** Clears the stored copy of a deleted key's material (running operations keep their own key). */
    private static void wipe(Entry e) {
        if (e.material != null) {
            Arrays.fill(e.material, (byte) 0);
        }
        e.key = null;
    }

    /** The metadata keystore2 returns: KEY_ID descriptor, SOFTWARE characteristics, certificates. */
    KeyMetadata metadata(Entry e) {
        KeyMetadata m = new KeyMetadata();
        KeyDescriptor id = new KeyDescriptor();
        id.domain = Domain.KEY_ID;
        id.nspace = e.id;
        m.key = id;
        m.keySecurityLevel = SecurityLevel.SOFTWARE;
        Authorization[] list = new Authorization[e.characteristics.length];
        for (int i = 0; i < list.length; i++) {
            list[i] = new Authorization();
            list[i].securityLevel = SecurityLevel.SOFTWARE;
            list[i].keyParameter = e.characteristics[i];
        }
        m.authorizations = list;
        m.certificate = e.certificate;
        m.certificateChain = e.chain;
        m.modificationTimeMs = e.modified;
        return m;
    }

    // ----- Encrypted storage -----

    private void load() {
        if (loaded) {
            if (unreadable != null) {
                throw HostKeystoreParams.error(ResponseCode.SYSTEM_ERROR, unreadable);
            }
            return;
        }
        loaded = true;
        File file = new File(DIRECTORY, KEYS);
        File pending = new File(DIRECTORY, KEYS + ".new");
        if (!file.exists() && pending.exists()) {
            file = pending; // A save was interrupted between delete and rename.
        }
        if (!file.exists()) {
            HostLog.record("keystore.load empty");
            return;
        }
        try {
            byte[] data = readFile(file);
            if (data.length < KEYS_MAGIC.length + 12 + 16
                    || !Arrays.equals(Arrays.copyOf(data, KEYS_MAGIC.length), KEYS_MAGIC)) {
                throw new IOException("not an AndroDos key store");
            }
            byte[] key = masterKey(false);
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, new SecretKeySpec(key, "AES"),
                    new GCMParameterSpec(128, data, KEYS_MAGIC.length, 12));
            cipher.updateAAD(data, 0, KEYS_MAGIC.length + 12);
            byte[] payload = cipher.doFinal(data, KEYS_MAGIC.length + 12, data.length - KEYS_MAGIC.length - 12);
            parse(payload);
            Arrays.fill(payload, (byte) 0);
            HostLog.record("keystore.load entries=" + aliases.size());
        } catch (IOException | GeneralSecurityException | RuntimeException e) {
            // Keep the file: never overwrite keys that could not be read.
            aliases.clear();
            ids.clear();
            unreadable = "Key store unreadable: " + e;
            HostLog.record("keystore.load " + unreadable);
            throw HostKeystoreParams.error(ResponseCode.SYSTEM_ERROR, unreadable);
        }
    }

    private void save() {
        if (unreadable != null) {
            throw HostKeystoreParams.error(ResponseCode.SYSTEM_ERROR, unreadable);
        }
        byte[] payload = null;
        try {
            payload = serialize();
            byte[] key = masterKey(true);
            byte[] nonce = new byte[12];
            random().nextBytes(nonce);
            byte[] header = new byte[KEYS_MAGIC.length + 12];
            System.arraycopy(KEYS_MAGIC, 0, header, 0, KEYS_MAGIC.length);
            System.arraycopy(nonce, 0, header, KEYS_MAGIC.length, 12);
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.ENCRYPT_MODE, new SecretKeySpec(key, "AES"), new GCMParameterSpec(128, nonce));
            cipher.updateAAD(header);
            byte[] sealed = cipher.doFinal(payload);
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            out.write(header);
            out.write(sealed);
            replace(new File(DIRECTORY, KEYS), out.toByteArray());
        } catch (IOException | GeneralSecurityException e) {
            HostLog.record("keystore.save " + e);
            throw HostKeystoreParams.error(ResponseCode.SYSTEM_ERROR, "Cannot store keys: " + e);
        } finally {
            if (payload != null) {
                Arrays.fill(payload, (byte) 0);
            }
        }
    }

    /** The per-app master key: unwrapped by DPAPI, or (when storing the first key) made and wrapped. */
    private byte[] masterKey(boolean create) throws IOException {
        if (master != null) {
            return master;
        }
        File file = new File(DIRECTORY, MASTER);
        if (file.exists()) {
            byte[] data = readFile(file);
            if (data.length <= MASTER_MAGIC.length
                    || !Arrays.equals(Arrays.copyOf(data, MASTER_MAGIC.length), MASTER_MAGIC)) {
                throw new IOException("not an AndroDos keystore master key");
            }
            byte[] key = HostKeystoreVault.unprotect(Arrays.copyOfRange(data, MASTER_MAGIC.length, data.length), entropy);
            if (key == null || key.length != 32) {
                throw new IOException("bad keystore master key");
            }
            master = key;
            HostLog.record("keystore.master dpapi-unprotected");
            return master;
        }
        if (!create) {
            throw new IOException("keystore master key missing");
        }
        byte[] key = new byte[32];
        random().nextBytes(key);
        byte[] blob = HostKeystoreVault.protect(key, entropy);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        out.write(MASTER_MAGIC);
        out.write(blob);
        replace(file, out.toByteArray());
        master = key;
        HostLog.record("keystore.master dpapi-protected");
        return master;
    }

    private byte[] serialize() throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        DataOutputStream out = new DataOutputStream(bytes);
        out.writeInt(PAYLOAD_VERSION);
        out.writeInt(aliases.size());
        for (Entry e : aliases.values()) {
            out.writeLong(e.id);
            out.writeUTF(e.alias);
            out.writeLong(e.modified);
            out.writeInt(e.remainingUses);
            writeBytes(out, e.material);
            writeBytes(out, e.certificate);
            writeBytes(out, e.chain);
            out.writeInt(e.characteristics.length);
            for (KeyParameter p : e.characteristics) {
                HostKeystoreParams.write(out, p);
            }
        }
        out.flush();
        return bytes.toByteArray();
    }

    private void parse(byte[] payload) throws IOException {
        DataInputStream in = new DataInputStream(new ByteArrayInputStream(payload));
        if (in.readInt() != PAYLOAD_VERSION) {
            throw new IOException("unknown key store version");
        }
        int count = in.readInt();
        for (int i = 0; i < count; i++) {
            Entry e = new Entry();
            e.id = in.readLong();
            e.alias = in.readUTF();
            e.modified = in.readLong();
            e.remainingUses = in.readInt();
            e.material = readBytes(in);
            e.certificate = readBytes(in);
            e.chain = readBytes(in);
            int n = in.readInt();
            if (n < 0 || n > 4096) {
                throw new IOException("corrupt key characteristics");
            }
            e.characteristics = new KeyParameter[n];
            for (int j = 0; j < n; j++) {
                e.characteristics[j] = HostKeystoreParams.read(in);
            }
            aliases.put(e.alias, e);
            ids.put(e.id, e);
        }
    }

    private static void writeBytes(DataOutputStream out, byte[] b) throws IOException {
        out.writeInt(b == null ? -1 : b.length);
        if (b != null) {
            out.write(b);
        }
    }

    private static byte[] readBytes(DataInputStream in) throws IOException {
        int n = in.readInt();
        if (n < 0) {
            return null;
        }
        if (n > (16 << 20)) {
            throw new IOException("corrupt key store entry");
        }
        byte[] b = new byte[n];
        in.readFully(b);
        return b;
    }

    private static byte[] readFile(File file) throws IOException {
        try (FileInputStream in = new FileInputStream(file)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[8192];
            for (int n; (n = in.read(buffer)) > 0; ) {
                out.write(buffer, 0, n);
            }
            return out.toByteArray();
        }
    }

    /** Writes the file through a ".new" copy, then renames it into place. */
    private static void replace(File file, byte[] data) throws IOException {
        if (!DIRECTORY.isDirectory()) {
            for (File d : new File[] {DIRECTORY.getParentFile(), DIRECTORY}) {
                try {
                    android.system.Os.mkdir(d.getPath(), 0700);
                } catch (android.system.ErrnoException e) {
                    if (e.errno != android.system.OsConstants.EEXIST) {
                        throw new IOException("Cannot create " + d, e);
                    }
                }
            }
        }
        File pending = new File(file.getPath() + ".new");
        try (FileOutputStream out = new FileOutputStream(pending)) {
            out.write(data);
            out.getFD().sync();
        }
        try {
            android.system.Os.rename(pending.getPath(), file.getPath());
        } catch (android.system.ErrnoException e) {
            // A rename that does not replace: remove the old file first (load
            // reads the ".new" copy if this is interrupted in between).
            if (file.exists() && !file.delete()) {
                throw new IOException("Cannot replace " + file, e);
            }
            try {
                android.system.Os.rename(pending.getPath(), file.getPath());
            } catch (android.system.ErrnoException again) {
                throw new IOException("Cannot store " + file, again);
            }
        }
    }
}
