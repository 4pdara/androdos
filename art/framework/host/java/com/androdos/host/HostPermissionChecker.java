// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.AppOpsManager;
import android.content.AttributionSourceState;
import android.os.Binder;
import android.os.IBinder;
import android.permission.IPermissionChecker;

/**
 * Host side of {@code IPermissionChecker} ({@code permission_checker},
 * PermissionCheckerService), which a content provider asks about its caller:
 * every UID the data goes to must hold the permission ({@link HostPermissions}),
 * and the permission's op, when it has one, must be allowed ({@link HostAppOpsService}).
 * Like that service, it records and watches nothing.
 */
final class HostPermissionChecker extends IPermissionChecker.Default {
    private final Binder binder = new Binder(DESCRIPTOR);
    private final HostAppOpsService ops;

    HostPermissionChecker(HostAppOpsService ops) {
        this.ops = ops;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static AttributionSourceState next(AttributionSourceState source) {
        return source.next == null || source.next.length == 0 ? null : source.next[0];
    }

    @Override
    public int checkPermission(String permission, AttributionSourceState source, String message, boolean forDataDelivery,
            boolean startDataDelivery, boolean fromDatasource, int attributedOp) {
        if (permission == null || source == null) {
            return PERMISSION_HARD_DENIED;
        }
        // The source of the data itself is not checked, only who gets it.
        int result = PERMISSION_GRANTED;
        for (AttributionSourceState s = fromDatasource ? next(source) : source; s != null; s = next(s)) {
            if (HostPermissions.check(permission, s.uid) != android.content.pm.PackageManager.PERMISSION_GRANTED) {
                return PERMISSION_HARD_DENIED;
            }
            int op = AppOpsManager.permissionToOpCode(permission);
            result = Math.max(result, op == AppOpsManager.OP_NONE ? PERMISSION_GRANTED : op(op, s));
        }
        return result;
    }

    @Override
    public int checkOp(int op, AttributionSourceState source, String message, boolean forDataDelivery, boolean startDataDelivery) {
        int result = source == null || op < 0 ? PERMISSION_HARD_DENIED : PERMISSION_GRANTED;
        for (AttributionSourceState s = source; s != null && op >= 0; s = next(s)) {
            result = Math.max(result, op(op, s));
        }
        return result;
    }

    private int op(int op, AttributionSourceState source) {
        int mode = ops.mode(op, source.uid, source.packageName);
        // MODE_DEFAULT: as the permission, which was checked.
        return mode == AppOpsManager.MODE_ALLOWED || mode == AppOpsManager.MODE_DEFAULT ? PERMISSION_GRANTED
                : mode == AppOpsManager.MODE_ERRORED ? PERMISSION_HARD_DENIED : PERMISSION_SOFT_DENIED;
    }

    @Override
    public void finishDataDelivery(int op, AttributionSourceState source, boolean fromDatasource) {
        // Nothing was started.
    }
}
