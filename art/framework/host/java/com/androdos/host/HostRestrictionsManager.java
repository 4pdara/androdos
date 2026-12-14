// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.IRestrictionsManager;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;

import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code IRestrictionsManager} ({@code restrictions}), which
 * {@link android.content.RestrictionsManager} needs (without it the manager
 * is null: Simple Keyboard's settings failed). No device or profile owner
 * exists on AndroDos, so an app has no managed restrictions: an empty bundle,
 * as RestrictionsManagerService returns, and no restrictions provider.
 */
final class HostRestrictionsManager extends IRestrictionsManager.Default {
    static final String DESCRIPTOR = "android.content.IRestrictionsManager";
    static final String SERVICE = "restrictions";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostRestrictionsManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public Bundle getApplicationRestrictions(String packageName) {
        return new Bundle();
    }

    @Override
    public List<Bundle> getApplicationRestrictionsPerAdminForUser(int userId, String packageName) {
        return new ArrayList<>();
    }

    @Override
    public boolean hasRestrictionsProvider() {
        return false;
    }
}
