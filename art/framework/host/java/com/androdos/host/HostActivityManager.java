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

    /**
     * The original WebViewFactory registers the app as a dependent of the
     * WebView provider (a device kills it when the provider is updated); the
     * runtime's provider is never replaced while an app runs.
     */
    @Override
    public void addPackageDependency(String packageName) {
        HostLog.record("activity.addPackageDependency " + packageName);
    }

    @Override
    public void attachApplication(IApplicationThread thread, long startSeq) throws RemoteException {
        HostLog.record("activity.attachApplication " + startSeq);
        HostActivityLauncher.attached(thread, startSeq);
    }

    private static final Object PROVIDERS = new Object();
    private static HostSettingsProvider settings;
    private static HostDocumentsProvider documents;
    private static HostMediaProvider media;
    private static HostDownloadProvider downloads;
    private static final java.util.Map<android.content.ContentProvider, ProviderInfo> infos = new java.util.HashMap<>();

    private static ProviderInfo providerInfo(String authority, String className, String packageName) {
        ProviderInfo info = new ProviderInfo();
        info.authority = authority;
        info.name = className;
        info.packageName = packageName;
        info.exported = true;
        info.applicationInfo = new ApplicationInfo();
        info.applicationInfo.packageName = packageName;
        info.applicationInfo.uid = 1000;
        return info;
    }

    private static <P extends android.content.ContentProvider> P attach(P provider, ProviderInfo info) {
        provider.attachInfo(ActivityThread.currentActivityThread().getSystemContext(), info);
        infos.put(provider, info);
        return provider;
    }

    /** The shared-storage documents provider (also used by the picker). */
    static HostDocumentsProvider documents() {
        synchronized (PROVIDERS) {
            if (documents == null) {
                ProviderInfo info = providerInfo(HostDocumentsProvider.AUTHORITY, HostDocumentsProvider.class.getName(),
                        "com.android.externalstorage");
                info.grantUriPermissions = true;
                info.readPermission = android.Manifest.permission.MANAGE_DOCUMENTS;
                info.writePermission = android.Manifest.permission.MANAGE_DOCUMENTS;
                documents = attach(new HostDocumentsProvider(), info);
            }
            return documents;
        }
    }

    /**
     * System content providers: {@code settings}, the shared-storage
     * documents ({@code com.android.externalstorage.documents}) and
     * {@code media} (no index), {@code downloads}
     * ({@link HostDownloadProvider}) and the calendar ({@link HostCalendar}).
     * Each is created on first use with the system context, as system_server
     * and the system apps host them, and handed out like any external provider (no
     * reference counting needed).
     */
    @Override
    public ContentProviderHolder getContentProvider(IApplicationThread caller, String callingPackage,
            String name, int userId, boolean stable) {
        HostLog.record("activity.getContentProvider " + name);
        if (userId != 0 || name == null) {
            return null;
        }
        // Not under PROVIDERS: while it is made it asks for the settings.
        ContentProviderHolder calendar = HostCalendar.AUTHORITY.equals(name) ? HostCalendar.holder() : null;
        if (calendar != null) {
            return calendar;
        }
        android.content.ContentProvider provider;
        synchronized (PROVIDERS) {
            if (HostSettingsProvider.AUTHORITY.equals(name)) {
                if (settings == null) {
                    settings = attach(new HostSettingsProvider(),
                            providerInfo(HostSettingsProvider.AUTHORITY, HostSettingsProvider.class.getName(), "android"));
                }
                provider = settings;
            } else if (HostDocumentsProvider.AUTHORITY.equals(name)) {
                provider = documents();
            } else if (HostMediaProvider.AUTHORITY.equals(name)) {
                if (media == null) {
                    media = attach(new HostMediaProvider(),
                            providerInfo(HostMediaProvider.AUTHORITY, HostMediaProvider.class.getName(), "com.android.providers.media"));
                }
                provider = media;
            } else if (HostDownloadProvider.AUTHORITY.equals(name)) {
                if (downloads == null) {
                    ProviderInfo info = providerInfo(HostDownloadProvider.AUTHORITY, HostDownloadProvider.class.getName(), "com.android.providers.downloads");
                    info.grantUriPermissions = true;
                    downloads = attach(new HostDownloadProvider(), info);
                }
                provider = downloads;
            } else {
                // A system app's provider (art/framework/SYSTEM-APPS.md), or none.
                provider = null;
            }
        }
        if (provider == null) {
            return HostSystemApps.provider(name, android.os.Process.myUid());
        }
        ProviderInfo info;
        synchronized (PROVIDERS) {
            info = infos.get(provider);
        }
        ContentProviderHolder holder = new ContentProviderHolder(info);
        holder.provider = provider.getIContentProvider();
        holder.noReleaseNeeded = true;
        return holder;
    }

    // The app's services (HostServiceRecords).

    @Override
    public android.content.ComponentName startService(IApplicationThread caller, android.content.Intent service,
            String resolvedType, boolean requireForeground, String callingPackage, String callingFeatureId, int userId) {
        return HostServiceRecords.start(service, resolvedType);
    }

    @Override
    public int stopService(IApplicationThread caller, android.content.Intent service, String resolvedType, int userId) {
        return HostServiceRecords.stop(service, resolvedType);
    }

    @Override
    public boolean stopServiceToken(android.content.ComponentName className, IBinder token, int startId) {
        return HostServiceRecords.stopToken(className, token, startId);
    }

    @Override
    public int bindService(IApplicationThread caller, IBinder token, android.content.Intent service, String resolvedType,
            android.app.IServiceConnection connection, long flags, String callingPackage, int userId) {
        return HostServiceRecords.bind(service, resolvedType, connection, flags);
    }

    @Override
    public int bindServiceInstance(IApplicationThread caller, IBinder token, android.content.Intent service,
            String resolvedType, android.app.IServiceConnection connection, long flags, String instanceName,
            String callingPackage, int userId) {
        return HostServiceRecords.bind(service, resolvedType, connection, flags);
    }

    @Override
    public boolean unbindService(android.app.IServiceConnection connection) {
        return HostServiceRecords.unbind(connection);
    }

    @Override
    public void publishService(IBinder token, android.content.Intent intent, IBinder service) {
        HostServiceRecords.publish(token, intent, service);
    }

    @Override
    public void serviceDoneExecuting(IBinder token, int type, int startId, int res, android.content.Intent intent) {
        // The host does not time services out; nothing waits for this.
    }

    @Override
    public void unbindFinished(IBinder token, android.content.Intent service) {
        HostServiceRecords.unbindFinished(token, service);
    }

    @Override
    public void setServiceForeground(android.content.ComponentName className, IBinder token, int id,
            android.app.Notification notification, int flags, int foregroundServiceType) {
        HostServiceRecords.foreground(token, id, notification, flags);
    }

    @Override
    public IBinder peekService(android.content.Intent service, String resolvedType, String callingPackage) {
        return HostServiceRecords.peek(service, resolvedType);
    }

    // Broadcasts and pending intents (HostBroadcasts).

    @Override
    public android.content.Intent registerReceiverWithFeature(IApplicationThread caller, String callerPackage,
            String callingFeatureId, String receiverId, android.content.IIntentReceiver receiver,
            android.content.IntentFilter filter, String requiredPermission, int userId, int flags) {
        return HostBroadcasts.register(receiver, filter, requiredPermission, flags);
    }

    @Override
    public void unregisterReceiver(android.content.IIntentReceiver receiver) {
        HostBroadcasts.unregister(receiver);
    }

    @Override
    public List<android.content.IntentFilter> getRegisteredIntentFilters(android.content.IIntentReceiver receiver) {
        return HostBroadcasts.filters(receiver);
    }

    @Override
    public int broadcastIntentWithFeature(IApplicationThread caller, String callingFeatureId,
            android.content.Intent intent, String resolvedType, android.content.IIntentReceiver resultTo, int resultCode,
            String resultData, android.os.Bundle map, String[] requiredPermissions, String[] excludePermissions,
            String[] excludePackages, int appOp, android.os.Bundle options, boolean serialized, boolean sticky, int userId) {
        return HostBroadcasts.deliver(intent, resolvedType, requiredPermissions, resultTo, resultCode, resultData, map);
    }

    @Override
    public void finishReceiver(IBinder who, int resultCode, String resultData, android.os.Bundle map,
            boolean abortBroadcast, int flags) {
        // Manifest receivers are delivered unordered with assumeDelivered;
        // nothing waits for this.
    }

    @Override
    public android.content.IIntentSender getIntentSenderWithFeature(int type, String packageName, String featureId,
            IBinder token, String resultWho, int requestCode, android.content.Intent[] intents, String[] resolvedTypes,
            int flags, android.os.Bundle options, int userId) {
        return HostBroadcasts.get(type, packageName, requestCode, intents, resolvedTypes, flags);
    }

    @Override
    public android.content.IIntentSender getIntentSender(int type, String packageName, IBinder token, String resultWho,
            int requestCode, android.content.Intent[] intents, String[] resolvedTypes, int flags,
            android.os.Bundle options, int userId) {
        return HostBroadcasts.get(type, packageName, requestCode, intents, resolvedTypes, flags);
    }

    @Override
    public void cancelIntentSender(android.content.IIntentSender sender) {
        HostBroadcasts.cancel(sender);
    }

    @Override
    public android.app.ActivityManager.PendingIntentInfo getInfoForIntentSender(android.content.IIntentSender sender) {
        HostBroadcasts.Sender s = HostBroadcasts.find(sender);
        android.app.ActivityManager.PendingIntentInfo other = s == null && sender != null ? HostPeer.senderInfo(sender) : null;
        if (other != null) {
            return other;
        }
        if (s == null) {
            return new android.app.ActivityManager.PendingIntentInfo(null, -1, false,
                    android.app.ActivityManager.INTENT_SENDER_UNKNOWN);
        }
        return new android.app.ActivityManager.PendingIntentInfo(s.packageName, android.os.Process.myUid(),
                s.immutable(), s.type);
    }

    @Override
    public android.content.Intent getIntentForIntentSender(android.content.IIntentSender sender) {
        HostBroadcasts.Sender s = HostBroadcasts.find(sender);
        return s == null ? null : new android.content.Intent(s.intents[s.intents.length - 1]);
    }

    @Override
    public boolean isIntentSenderTargetedToPackage(android.content.IIntentSender sender) {
        HostBroadcasts.Sender s = HostBroadcasts.find(sender);
        if (s == null) {
            return false;
        }
        for (android.content.Intent i : s.intents) {
            if (i.getPackage() == null && i.getComponent() == null) {
                return false;
            }
        }
        return true;
    }

    @Override
    public boolean registerIntentSenderCancelListenerEx(android.content.IIntentSender sender,
            com.android.internal.os.IResultReceiver receiver) {
        // Another process's: its end is not watched here (false would mean it is cancelled).
        return sender != null && HostPeer.maker(sender.asBinder()) != null || HostBroadcasts.addCancelListener(sender, receiver);
    }

    @Override
    public void unregisterIntentSenderCancelListener(android.content.IIntentSender sender,
            com.android.internal.os.IResultReceiver receiver) {
        HostBroadcasts.removeCancelListener(sender, receiver);
    }

    @Override
    public int sendIntentSender(IApplicationThread caller, android.content.IIntentSender target, IBinder whitelistToken,
            int code, android.content.Intent intent, String resolvedType, android.content.IIntentReceiver finishedReceiver,
            String requiredPermission, android.os.Bundle options) {
        return HostBroadcasts.send(target, code, intent, resolvedType, finishedReceiver, requiredPermission);
    }

    @Override
    public void finishAttachApplication(long startSeq, long timestampApplicationOnCreateNs) {
        HostLog.record("activity.finishAttachApplication " + startSeq);
        HostActivityLauncher.applicationBound(startSeq);
    }

    // What the app asks about its own process (HostProcessInfo).

    @Override
    public List<android.app.ActivityManager.RunningAppProcessInfo> getRunningAppProcesses() {
        return HostProcessInfo.processes();
    }

    @Override
    public void getMyMemoryState(android.app.ActivityManager.RunningAppProcessInfo out) {
        HostProcessInfo.fill(out);
    }

    @Override
    public void getMemoryInfo(android.app.ActivityManager.MemoryInfo out) {
        HostProcessInfo.memory(out);
    }

    @Override
    public android.os.Debug.MemoryInfo[] getProcessMemoryInfo(int[] pids) {
        return HostProcessInfo.memory(pids);
    }

    @Override
    public List<android.app.ActivityManager.RunningServiceInfo> getServices(int maxNum, int flags) {
        return HostServiceRecords.describe(maxNum);
    }

    /** For the app itself ({@link HostProcessInfo#state}). */
    @Override
    public int getUidProcessState(int uid, String callingPackage) {
        return HostPermissions.ownUid(uid) ? HostProcessInfo.state() : android.app.ActivityManager.PROCESS_STATE_NONEXISTENT;
    }

    @Override
    public int getPackageProcessState(String packageName, String callingPackage) {
        return HostActivityLauncher.packageName().equals(packageName) ? HostProcessInfo.state()
                : android.app.ActivityManager.PROCESS_STATE_NONEXISTENT;
    }

    @Override
    public boolean isUidActive(int uid, String callingPackage) {
        return HostPermissions.ownUid(uid);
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
        return HostPermissions.checkUri(uri, uid, mode);
    }

    @Override
    public int checkContentUriPermissionFull(Uri uri, int pid, int uid, int mode, int userId) {
        return HostPermissions.checkUri(uri, uid, mode);
    }

    @Override
    public int[] checkUriPermissions(List<Uri> uris, int pid, int uid, int mode, int userId, IBinder callerToken) {
        int[] result = new int[uris.size()];
        for (int i = 0; i < result.length; i++) {
            result[i] = HostPermissions.checkUri(uris.get(i), uid, mode);
        }
        return result;
    }

    @Override
    public void grantUriPermission(IApplicationThread caller, String targetPkg, Uri uri, int mode, int userId) {
        if (uri == null || targetPkg == null) {
            throw new IllegalArgumentException("null " + (uri == null ? "uri" : "target"));
        }
        HostPackage target = HostPeer.elsewhere(targetPkg);
        if (target != null && !HostUriGrants.give(uri, mode, target.uid)) {
            throw new SecurityException("Provider of " + uri.getAuthority() + " does not allow granting of Uri permissions");
        }
    }

    @Override
    public void revokeUriPermission(IApplicationThread caller, String targetPackage, Uri uri, int mode, int userId) {
        HostPackage target = targetPackage == null ? null : HostPeer.elsewhere(targetPackage);
        if (uri != null && (targetPackage == null || target != null)) {
            HostUriGrants.takeBack(uri, mode, target == null ? 0 : target.uid);
        }
    }
}
