// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.usage.ExternalStorageStats;
import android.app.usage.IStorageStatsManager;
import android.app.usage.StorageStats;
import android.content.pm.ApplicationInfo;
import android.os.Binder;
import android.os.IBinder;
import android.os.ParcelableException;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructStat;

import java.io.File;

/**
 * Host side of {@code IStorageStatsManager} ({@code storagestats}): the size
 * and free space of the drive behind /data, and the app's own sizes, counted
 * from its files. Other apps' sizes need PACKAGE_USAGE_STATS, as
 * StorageStatsService says.
 */
final class HostStorageStats extends IStorageStatsManager.Default {
    static final String DESCRIPTOR = "android.app.usage.IStorageStatsManager";
    static final String SERVICE = "storagestats";
    private static final long CACHE_QUOTA = 64L * 1024 * 1024;  // StorageStatsService's default
    private final Binder binder = new Binder(DESCRIPTOR);
    private final ApplicationInfo app;

    HostStorageStats(ApplicationInfo app) {
        this.app = app;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    /** Only the internal volume exists (a null UUID). */
    private static void volume(String uuid) {
        if (uuid != null) {
            throw new ParcelableException(new java.io.IOException("Failed to find storage device for UUID " + uuid));
        }
    }

    private static SecurityException denied() {
        return new SecurityException("Neither user " + Binder.getCallingUid() + " nor current process has android.permission.PACKAGE_USAGE_STATS.");
    }

    @Override
    public long getTotalBytes(String uuid, String caller) {
        volume(uuid);
        return new File(app.dataDir).getTotalSpace();
    }

    @Override
    public long getFreeBytes(String uuid, String caller) {
        volume(uuid);
        return new File(app.dataDir).getUsableSpace();
    }

    @Override
    public long getCacheBytes(String uuid, String caller) {
        volume(uuid);
        return size(new File(app.dataDir, "cache"));
    }

    @Override
    public long getCacheQuotaBytes(String uuid, int uid, String caller) {
        volume(uuid);
        return CACHE_QUOTA;
    }

    @Override
    public StorageStats queryStatsForPackage(String uuid, String packageName, int user, String caller) {
        volume(uuid);
        if (!app.packageName.equals(packageName)) {
            throw denied();
        }
        return own();
    }

    @Override
    public StorageStats queryStatsForUid(String uuid, int uid, String caller) {
        volume(uuid);
        if (uid != app.uid) {
            throw denied();
        }
        return own();
    }

    @Override
    public StorageStats queryArtManagedStats(String packageName, int user, int uid) {
        return new StorageStats();
    }

    @Override
    public StorageStats queryStatsForUser(String uuid, int user, String caller) {
        throw denied();
    }

    @Override
    public ExternalStorageStats queryExternalStatsForUser(String uuid, int user, String caller) {
        throw denied();
    }

    private StorageStats own() {
        StorageStats stats = new StorageStats();
        stats.packageName = app.packageName;
        stats.uid = app.uid;
        stats.userHandle = android.os.UserHandle.getUserId(app.uid);
        long apks = size(new File(app.sourceDir));
        if (app.splitSourceDirs != null) {
            for (String split : app.splitSourceDirs) {
                apks += size(new File(split));
            }
        }
        long libraries = size(new File(app.nativeLibraryDir));
        stats.apkBytes = apks;
        stats.libBytes = libraries;
        stats.codeBytes = apks + libraries;
        File data = new File(app.dataDir);
        stats.cacheBytes = size(new File(data, "cache")) + size(new File(data, "code_cache"));
        // The libraries lie under the data directory here (nativeLibraryDir).
        long all = size(data);
        stats.dataBytes = Math.max(0, app.nativeLibraryDir.startsWith(app.dataDir) ? all - libraries : all);
        return stats;
    }

    /** Bytes of a file or of everything under a directory; links are not followed, what vanishes counts nothing. */
    private static long size(File at) {
        try {
            StructStat stat = Os.lstat(at.getPath());
            if (!OsConstants.S_ISDIR(stat.st_mode)) {
                return OsConstants.S_ISREG(stat.st_mode) ? stat.st_size : 0;
            }
        } catch (ErrnoException e) {
            return 0;
        }
        long total = 0;
        File[] children = at.listFiles();
        if (children != null) {
            for (File child : children) {
                total += size(child);
            }
        }
        return total;
    }
}
