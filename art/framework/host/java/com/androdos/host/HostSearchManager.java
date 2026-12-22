// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityThread;
import android.app.ISearchManager;
import android.app.SearchableInfo;
import android.content.ComponentName;
import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.IBinder;

/**
 * Host side of {@code ISearchManager} ({@code search}). Without it
 * {@code getSystemService(SEARCH_SERVICE)} throws, which every app with a
 * search field in its bar does. It answers for the app's own activities, from
 * their {@code android.app.searchable} description; there is no global search.
 */
final class HostSearchManager extends ISearchManager.Default {
    static final String DESCRIPTOR = "android.app.ISearchManager";
    static final String SERVICE = Context.SEARCH_SERVICE;
    private final Binder binder = new Binder(DESCRIPTOR);

    HostSearchManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public SearchableInfo getSearchableInfo(ComponentName activity) {
        Context context = ActivityThread.currentApplication();
        if (activity == null || context == null) {
            return null;
        }
        try {
            return SearchableInfo.getActivityMetaData(context,
                    context.getPackageManager().getActivityInfo(activity, PackageManager.GET_META_DATA), 0);
        } catch (PackageManager.NameNotFoundException e) {
            return null;
        }
    }
}
