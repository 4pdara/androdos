// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.role.IRoleManager;
import android.os.Binder;
import android.os.IBinder;

import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code IRoleManager} ({@code role}), which
 * {@link android.app.role.RoleManager} needs (without it the manager is null:
 * URLCheck and Fossify Launcher failed). AndroDos runs one app at a time and
 * has no role controller: no role is available to request, none is held and
 * no role has holders, as RoleService answers for a role the device does not
 * offer. Requests to change holders complete with failure through their
 * callback (RoleManager's result is false).
 */
final class HostRoleManager extends IRoleManager.Default {
    static final String DESCRIPTOR = "android.app.role.IRoleManager";
    static final String SERVICE = "role";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostRoleManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public boolean isRoleAvailableAsUser(String roleName, int userId) {
        HostLog.record("role.isRoleAvailable " + roleName + " false");
        return false;
    }

    @Override
    public boolean isRoleHeldAsUser(String roleName, String packageName, int userId) {
        return false;
    }

    @Override
    public List<String> getRoleHoldersAsUser(String roleName, int userId) {
        return new ArrayList<>();
    }

    @Override
    public void addRoleHolderAsUser(String roleName, String packageName, int flags, int userId, android.os.RemoteCallback callback) {
        fail(callback);
    }

    @Override
    public void removeRoleHolderAsUser(String roleName, String packageName, int flags, int userId, android.os.RemoteCallback callback) {
        fail(callback);
    }

    @Override
    public void clearRoleHoldersAsUser(String roleName, int flags, int userId, android.os.RemoteCallback callback) {
        fail(callback);
    }

    private static void fail(android.os.RemoteCallback callback) {
        // RoleManager reads a null result as failure.
        if (callback != null) {
            callback.sendResult(null);
        }
    }

    @Override
    public List<String> getHeldRolesFromControllerAsUser(String packageName, int userId) {
        return new ArrayList<>();
    }

    @Override
    public boolean isRoleVisibleAsUser(String roleName, int userId) {
        return false;
    }
}
