// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.appwidget.AppWidgetProviderInfo;
import android.content.ComponentName;
import android.content.pm.ParceledListSlice;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;

import com.android.internal.appwidget.IAppWidgetService;

import java.util.ArrayList;

/**
 * Host side of {@code IAppWidgetService} ({@code appwidget}), which
 * {@link android.appwidget.AppWidgetManager} needs (without it the manager is
 * null: Calculator++'s widget receiver and Loop's widget updater failed).
 * AndroDos has no launcher or widget host yet, so the answers are those of a
 * device where none of the app's widgets is placed: no widget ids, no
 * installed providers listed, pinning a widget not supported, updates for
 * ids that do not exist ignored (as AppWidgetServiceImpl ignores unknown ids).
 */
final class HostAppWidgetService extends IAppWidgetService.Default {
    static final String DESCRIPTOR = "com.android.internal.appwidget.IAppWidgetService";
    static final String SERVICE = "appwidget";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostAppWidgetService() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public int[] getAppWidgetIds(ComponentName provider) {
        HostLog.record("appwidget.getAppWidgetIds " + (provider == null ? null : provider.getShortClassName()) + " 0");
        return new int[0];
    }

    @Override
    public int[] getAppWidgetIdsForHost(String callingPackage, int hostId) {
        return new int[0];
    }

    @Override
    public ParceledListSlice getInstalledProvidersForProfile(int categoryFilter, int profileId, String packageName) {
        return new ParceledListSlice<>(new ArrayList<AppWidgetProviderInfo>());
    }

    @Override
    public Bundle getAppWidgetOptions(String callingPackage, int appWidgetId) {
        return new Bundle();
    }

    @Override
    public boolean isRequestPinAppWidgetSupported() {
        return false;
    }

    @Override
    public boolean requestPinAppWidget(String callingPackage, ComponentName providerComponent, Bundle extras, android.content.IntentSender resultIntent) {
        return false;
    }

    @Override
    public boolean isBoundWidgetPackage(String packageName, int userId) {
        return false;
    }
}
