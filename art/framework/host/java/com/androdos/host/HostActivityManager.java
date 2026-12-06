// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IActivityManager;
import android.app.ActivityThread;
import android.app.ContentProviderHolder;
import android.app.IApplicationThread;
import android.content.pm.ApplicationInfo;
import android.content.pm.ProviderInfo;
import android.net.Uri;
import android.os.Binder;
import android.os.IBinder;
import android.os.RemoteException;

import java.util.List;

/**
 * Host side of {@code IActivityManager}. It extends the AIDL-generated
 * {@code Default}, so only methods the app process actually calls are written.
 * The binder carries this object as its local interface, so the original
 * {@code IActivityManager.Stub.asInterface} and {@code ActivityManager.getService()}
 * return it without a transaction.
 *
 * <p>{@code attachApplication} and {@code finishAttachApplication} are the two
 * calls the original {@code ActivityThread} makes while it starts; they are
 * handed to {@link HostActivityLauncher}, which plays the system side.
 */
public final class HostActivityManager extends IActivityManager.Default {
    static final String DESCRIPTOR = "android.app.IActivityManager";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostActivityManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public void attachApplication(IApplicationThread thread, long startSeq) throws RemoteException {
        HostLog.record("activity.attachApplication " + startSeq);
        HostActivityLauncher.attached(thread, startSeq);
    }

    private HostSettingsProvider settings;

    /**
     * System content providers. Only {@code settings} exists; it is created on
     * first use with the system context, as system_server hosts it, and handed
     * out like any external provider (no reference counting needed).
     */
    @Override
    public ContentProviderHolder getContentProvider(IApplicationThread caller, String callingPackage,
            String name, int userId, boolean stable) {
        HostLog.record("activity.getContentProvider " + name);
        if (!HostSettingsProvider.AUTHORITY.equals(name) || userId != 0) {
            return null;
        }
        synchronized (this) {
            ProviderInfo info = new ProviderInfo();
            info.authority = HostSettingsProvider.AUTHORITY;
            info.name = HostSettingsProvider.class.getName();
            info.packageName = "android";
            info.exported = true;
            info.applicationInfo = new ApplicationInfo();
            info.applicationInfo.packageName = "android";
            info.applicationInfo.uid = 1000;
            if (settings == null) {
                settings = new HostSettingsProvider();
                settings.attachInfo(ActivityThread.currentActivityThread().getSystemContext(), info);
            }
            ContentProviderHolder holder = new ContentProviderHolder(info);
            holder.provider = settings.getIContentProvider();
            holder.noReleaseNeeded = true;
            return holder;
        }
    }

    @Override
    public void finishAttachApplication(long startSeq, long timestampApplicationOnCreateNs) {
        HostLog.record("activity.finishAttachApplication " + startSeq);
        HostActivityLauncher.applicationBound(startSeq);
    }

    // The AIDL defaults (0) would grant every permission and URI: the policy
    // is HostPermissions.
    @Override
    public int checkPermission(String permission, int pid, int uid) {
        return HostPermissions.check(permission, uid);
    }

    @Override
    public int checkPermissionForDevice(String permission, int pid, int uid, int deviceId) {
        return HostPermissions.check(permission, uid);
    }

    @Override
    public int checkUriPermission(Uri uri, int pid, int uid, int mode, int userId, IBinder callerToken) {
        return HostPermissions.checkUri(uri, uid);
    }

    @Override
    public int checkContentUriPermissionFull(Uri uri, int pid, int uid, int mode, int userId) {
        return HostPermissions.checkUri(uri, uid);
    }

    @Override
    public int[] checkUriPermissions(List<Uri> uris, int pid, int uid, int mode, int userId, IBinder callerToken) {
        int[] result = new int[uris.size()];
        for (int i = 0; i < result.length; i++) {
            result[i] = HostPermissions.checkUri(uris.get(i), uid);
        }
        return result;
    }
}
