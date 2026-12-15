// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ILocaleManager;
import android.content.res.Resources;
import android.os.Binder;
import android.os.IBinder;
import android.os.LocaleList;

/**
 * Host side of {@code ILocaleManager} ({@code locale}), which
 * {@link android.app.LocaleManager} needs (Read You's AppCompat per-app
 * language support found no service: matrix run 49607919329). As
 * LocaleManagerService answers for an app that never chose a language: its
 * application locales are the empty list, and the system locales are the
 * device's (the host configuration's). A language the app sets is kept for
 * this run and returned by later reads, as the service stores it; the host
 * does not persist it or restart the app's activities for it.
 */
final class HostLocaleManager extends ILocaleManager.Default {
    static final String DESCRIPTOR = "android.app.ILocaleManager";
    static final String SERVICE = "locale";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final String packageName;
    private LocaleList applicationLocales = LocaleList.getEmptyLocaleList();

    HostLocaleManager(String packageName) {
        this.packageName = packageName;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public synchronized void setApplicationLocales(String name, int userId, LocaleList locales, boolean fromDelegate) {
        if (!packageName.equals(name)) {
            throw new SecurityException("AndroDos: locales of another package (" + name + ")");
        }
        applicationLocales = locales != null ? locales : LocaleList.getEmptyLocaleList();
        HostLog.record("locale.setApplicationLocales " + applicationLocales.toLanguageTags());
    }

    @Override
    public synchronized LocaleList getApplicationLocales(String name, int userId) {
        return packageName.equals(name) ? applicationLocales : LocaleList.getEmptyLocaleList();
    }

    @Override
    public LocaleList getSystemLocales() {
        return Resources.getSystem().getConfiguration().getLocales();
    }
}
