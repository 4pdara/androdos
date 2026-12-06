// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.Environment;
import android.os.IBinder;
import android.os.UserHandle;
import android.os.storage.IStorageManager;
import android.os.storage.StorageVolume;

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
}
