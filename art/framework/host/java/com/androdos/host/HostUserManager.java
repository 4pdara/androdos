// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.UserInfo;
import android.os.Binder;
import android.os.IBinder;
import android.os.IUserManager;
import android.os.UserHandle;

/**
 * Host side of {@code IUserManager} ({@code user}). AndroDos runs one Android
 * user, user 0, which is always running and unlocked (there is no separate
 * credential-encrypted storage stage). Other users do not exist.
 */
final class HostUserManager extends IUserManager.Default {
    static final String DESCRIPTOR = "android.os.IUserManager";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostUserManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static boolean owner(int userId) {
        return userId == UserHandle.USER_SYSTEM;
    }

    @Override
    public boolean isUserUnlocked(int userId) {
        HostLog.record("user.isUserUnlocked " + userId);
        return owner(userId);
    }

    @Override
    public boolean isUserUnlockingOrUnlocked(int userId) {
        HostLog.record("user.isUserUnlockingOrUnlocked " + userId);
        return owner(userId);
    }

    @Override
    public boolean isUserRunning(int userId) {
        HostLog.record("user.isUserRunning " + userId);
        return owner(userId);
    }

    @Override
    public boolean isUserForeground(int userId) {
        HostLog.record("user.isUserForeground " + userId);
        return owner(userId);
    }

    @Override
    public UserInfo getUserInfo(int userId) {
        HostLog.record("user.getUserInfo " + userId);
        if (!owner(userId)) {
            return null;
        }
        return new UserInfo(UserHandle.USER_SYSTEM, "AndroDos",
                UserInfo.FLAG_PRIMARY | UserInfo.FLAG_ADMIN | UserInfo.FLAG_FULL | UserInfo.FLAG_SYSTEM);
    }

    // The user's profiles are the user itself (no work or private profile).
    @Override
    public int[] getProfileIds(int userId, boolean enabledOnly) {
        HostLog.record("user.getProfileIds " + userId);
        return owner(userId) ? new int[] {UserHandle.USER_SYSTEM} : new int[0];
    }

    @Override
    public java.util.List<UserInfo> getProfiles(int userId, boolean enabledOnly) {
        HostLog.record("user.getProfiles " + userId);
        java.util.List<UserInfo> profiles = new java.util.ArrayList<>();
        if (owner(userId)) {
            profiles.add(getUserInfo(userId));
        }
        return profiles;
    }

    @Override
    public UserInfo getProfileParent(int userId) {
        HostLog.record("user.getProfileParent " + userId);
        return null;
    }

    /** None, never null: the original UserManager hands the bundle to the app. */
    @Override
    public android.os.Bundle getUserRestrictions(int userId) {
        return new android.os.Bundle();
    }

    /** No administrator configures the apps. */
    @Override
    public android.os.Bundle getApplicationRestrictions(String packageName) {
        return new android.os.Bundle();
    }

    @Override
    public android.os.Bundle getApplicationRestrictionsForUser(String packageName, int userId) {
        return new android.os.Bundle();
    }

    @Override
    public boolean isAdminUser(int userId) {
        return owner(userId);
    }
}
