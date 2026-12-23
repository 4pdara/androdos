// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.Environment;
import android.os.IBinder;
import android.os.UserHandle;
import android.os.storage.IStorageManager;
import android.os.storage.DiskInfo;
import android.os.storage.StorageVolume;
import android.os.storage.VolumeInfo;
import android.os.storage.VolumeRecord;

import java.io.File;

/**
 * Host side of {@code IStorageManager} ({@code mount}): one primary, emulated,
 * mounted volume at {@code /storage/emulated/0}, as vold reports it. That path
 * is a guest mount (guest_system_mount.hpp) of the app's own
 * {@code ANDROID_DATA/media/0} (the role of {@code /data/media/0}), inside the
 * app's AppContainer data directory, so no host path is shown to the app and
 * {@code Environment.getExternalStorageDirectory()} and the public
 * directories under it are private to the app on Windows. Other calls keep the
 * AIDL defaults.
 *
 * <p>{@link #getVolumes} names the two volumes every device has, the internal
 * one and the emulated storage on it; StorageManager.getUuidForPath and
 * getAllocatableBytes (download managers, media apps) work on them.
 */
final class HostStorageManager extends IStorageManager.Default {
    static final String DESCRIPTOR = "android.os.storage.IStorageManager";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final File root;

    HostStorageManager(File root) {
        this.root = root;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public StorageVolume[] getVolumeList(int userId, String callingPackage, int flags) {
        HostLog.record("mount.getVolumeList " + callingPackage + " flags=0x" + Integer.toHexString(flags));
        return new StorageVolume[] {
            new StorageVolume("emulated;" + userId, root, root, "AndroDos", true, false, true, false, false, 0L,
                    UserHandle.of(userId), null, null, Environment.MEDIA_MOUNTED)
        };
    }

    private static VolumeInfo volume(String id, int type, File path) {
        VolumeInfo volume = new VolumeInfo(id, type, null, null);
        volume.state = VolumeInfo.STATE_MOUNTED;
        volume.path = path.getPath();
        volume.mountFlags = VolumeInfo.MOUNT_FLAG_PRIMARY;
        return volume;
    }

    @Override
    public VolumeInfo[] getVolumes(int flags) {
        VolumeInfo internal = volume(VolumeInfo.ID_PRIVATE_INTERNAL, VolumeInfo.TYPE_PRIVATE, Environment.getDataDirectory());
        VolumeInfo emulated = volume(VolumeInfo.ID_EMULATED_INTERNAL + ";0", VolumeInfo.TYPE_EMULATED, root.getParentFile());
        emulated.internalPath = root.getParent();
        emulated.mountUserId = 0;
        return new VolumeInfo[] {internal, emulated};
    }

    @Override
    public DiskInfo[] getDisks() {
        return new DiskInfo[0];
    }

    @Override
    public VolumeRecord[] getVolumeRecords(int flags) {
        return new VolumeRecord[0];
    }

    /** What is free; no other app's cache is cleared for it. */
    @Override
    public long getAllocatableBytes(String volumeUuid, int flags, String callingPackage) {
        android.content.pm.ApplicationInfo app = HostActivityLauncher.applicationInfo();
        return Math.max(0, new File(app == null ? Environment.getDataDirectory().getPath() : app.dataDir).getUsableSpace());
    }

    /** Enough space is checked, as on a device; none is reserved. */
    @Override
    public void allocateBytes(String volumeUuid, long bytes, int flags, String callingPackage) {
        long allocatable = getAllocatableBytes(volumeUuid, flags, callingPackage);
        if (bytes > allocatable) {
            throw new android.os.ParcelableException(new java.io.IOException(
                    "Failed to allocate " + bytes + " because only " + allocatable + " allocatable"));
        }
    }

    @Override
    public long getCacheQuotaBytes(String volumeUuid, int uid) {
        return HostStorageStats.CACHE_QUOTA;
    }

    @Override
    public long getCacheSizeBytes(String volumeUuid, int uid) {
        android.content.pm.ApplicationInfo app = HostActivityLauncher.applicationInfo();
        return app == null || uid != app.uid ? 0 : HostStorageStats.size(new File(app.dataDir, "cache"));
    }
}
