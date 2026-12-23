// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.AppOpsManager;
import android.app.SyncNotedAppOp;
import android.content.AttributionSource;
import android.content.AttributionSourceState;
import android.os.Binder;
import android.os.IBinder;

import com.android.internal.app.IAppOpsService;

/**
 * Host side of {@code IAppOpsService} ({@code appops}). The mode of an op is
 * the platform default ({@code AppOpsManager.opToDefaultMode}), as for an app
 * whose modes nobody changed, so ops whose default is {@code MODE_DEFAULT}
 * fall back to the permission ({@link HostPermissions}). All-files access
 * ({@code OP_MANAGE_EXTERNAL_STORAGE}) follows that policy too: allowed when
 * the app requests it, because its storage is its own. The ops of the
 * microphone, location and camera follow the user's decision
 * ({@link HostDeviceAccess}): ignored without it, as on a device, where an app
 * for API 22 or older holds the permission all the same. Ops of other UIDs or
 * packages are errored. Nothing is recorded or watched.
 */
final class HostAppOpsService extends IAppOpsService.Default {
    static final String DESCRIPTOR = "com.android.internal.app.IAppOpsService";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final String packageName;

    HostAppOpsService(String packageName) {
        this.packageName = packageName;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    /** Whether the package is one of the UID's (AppOpsService.verifyAndGetBypass). */
    private boolean known(int uid, String pkg) {
        if (HostPermissions.ownUid(uid) && (pkg == null || packageName.equals(pkg))) {
            return true;
        }
        if (HostRemote.user() == 0 || HostActivityLauncher.packages() == null) {
            return false;
        }
        String[] names = HostActivityLauncher.packages().getPackagesForUid(uid);
        return names != null && (pkg == null || java.util.Arrays.asList(names).contains(pkg));
    }

    int mode(int code, int uid, String pkg) {
        if (!known(uid, pkg)) {
            return AppOpsManager.MODE_ERRORED;
        }
        if (!HostPermissions.ownUid(uid)) {
            // Another package's, asked by a system app about its caller: what guards the op is its permission.
            String guard = AppOpsManager.opToPermission(code);
            return guard != null && HostDeviceAccess.device(guard) != null && !HostPermissions.holds(guard, uid)
                    ? AppOpsManager.MODE_IGNORED : AppOpsManager.opToDefaultMode(code);
        }
        if (code == AppOpsManager.OP_MANAGE_EXTERNAL_STORAGE) {
            return HostPermissions.holds(android.Manifest.permission.MANAGE_EXTERNAL_STORAGE, uid)
                    ? AppOpsManager.MODE_ALLOWED : AppOpsManager.MODE_ERRORED;
        }
        String permission = AppOpsManager.opToPermission(code);
        if (HostDeviceAccess.device(permission) != null) {
            String device = HostPermissions.device(permission, uid);
            String decision = device == null ? HostDeviceAccess.DENIED : HostDeviceAccess.check(device);
            return HostDeviceAccess.ALLOWED.equals(decision)
                    || HostDeviceAccess.UNASKED.equals(decision) && HostPermissions.beforeRuntimePermissions()
                    ? AppOpsManager.MODE_ALLOWED : AppOpsManager.MODE_IGNORED;
        }
        return AppOpsManager.opToDefaultMode(code);
    }

    private SyncNotedAppOp noted(int code, int uid, String pkg, String attributionTag) {
        return new SyncNotedAppOp(mode(code, uid, pkg), code, attributionTag, pkg);
    }

    @Override
    public int checkOperation(int code, int uid, String pkg) {
        return mode(code, uid, pkg);
    }

    @Override
    public int checkOperationRaw(int code, int uid, String pkg, String attributionTag) {
        return mode(code, uid, pkg);
    }

    @Override
    public int checkOperationForDevice(int code, int uid, String pkg, String attributionTag, int virtualDeviceId) {
        return mode(code, uid, pkg);
    }

    @Override
    public int checkOperationRawForDevice(int code, int uid, String pkg, String attributionTag, int virtualDeviceId) {
        return mode(code, uid, pkg);
    }

    @Override
    public int checkAudioOperation(int code, int usage, int uid, String pkg) {
        return mode(code, uid, pkg);
    }

    @Override
    public int checkPackage(int uid, String pkg) {
        return known(uid, pkg) && pkg != null
                ? AppOpsManager.MODE_ALLOWED : AppOpsManager.MODE_ERRORED;
    }

    @Override
    public int permissionToOpCode(String permission) {
        return AppOpsManager.permissionToOpCode(permission);
    }

    @Override
    public SyncNotedAppOp noteOperation(int code, int uid, String pkg, String attributionTag,
            boolean shouldCollectAsyncNotedOp, String message, boolean shouldCollectMessage) {
        return noted(code, uid, pkg, attributionTag);
    }

    @Override
    public SyncNotedAppOp noteOperationForDevice(int code, int uid, String pkg, String attributionTag,
            int virtualDeviceId, boolean shouldCollectAsyncNotedOp, String message, boolean shouldCollectMessage) {
        return noted(code, uid, pkg, attributionTag);
    }

    @Override
    public SyncNotedAppOp startOperation(IBinder clientId, int code, int uid, String pkg, String attributionTag,
            boolean startIfModeDefault, boolean shouldCollectAsyncNotedOp, String message,
            boolean shouldCollectMessage, int attributionFlags, int attributionChainId) {
        return noted(code, uid, pkg, attributionTag);
    }

    @Override
    public SyncNotedAppOp startOperationForDevice(IBinder clientId, int code, int uid, String pkg,
            String attributionTag, int virtualDeviceId, boolean startIfModeDefault,
            boolean shouldCollectAsyncNotedOp, String message, boolean shouldCollectMessage,
            int attributionFlags, int attributionChainId) {
        return noted(code, uid, pkg, attributionTag);
    }

    @Override
    public SyncNotedAppOp noteProxyOperation(int code, AttributionSource source, boolean shouldCollectAsyncNotedOp,
            String message, boolean shouldCollectMessage, boolean skipProxyOperation) {
        return noted(code, source.getUid(), source.getPackageName(), source.getAttributionTag());
    }

    @Override
    public SyncNotedAppOp noteProxyOperationWithState(int code, AttributionSourceState state,
            boolean shouldCollectAsyncNotedOp, String message, boolean shouldCollectMessage,
            boolean skipProxyOperation) {
        return noted(code, state.uid, state.packageName, state.attributionTag);
    }

    @Override
    public SyncNotedAppOp startProxyOperation(IBinder clientId, int code, AttributionSource source,
            boolean startIfModeDefault, boolean shouldCollectAsyncNotedOp, String message,
            boolean shouldCollectMessage, boolean skipProxyOperation, int proxyAttributionFlags,
            int proxiedAttributionFlags, int attributionChainId) {
        return noted(code, source.getUid(), source.getPackageName(), source.getAttributionTag());
    }

    @Override
    public SyncNotedAppOp startProxyOperationWithState(IBinder clientId, int code, AttributionSourceState state,
            boolean startIfModeDefault, boolean shouldCollectAsyncNotedOp, String message,
            boolean shouldCollectMessage, boolean skipProxyOperation, int proxyAttributionFlags,
            int proxiedAttributionFlags, int attributionChainId) {
        return noted(code, state.uid, state.packageName, state.attributionTag);
    }
}
