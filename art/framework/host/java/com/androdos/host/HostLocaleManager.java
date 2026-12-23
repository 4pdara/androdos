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
 * device's (the host configuration's: the Windows user's display languages,
 * {@link #systemLocales}). A language the app sets is kept for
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

    /**
     * {source, Windows language names...} (framework_surface.cpp): the
     * Windows user's display languages in order of preference
     * (GetUserPreferredUILanguages), or a test controller's list.
     */
    private static native String[] nativeWindowsLanguages();

    /**
     * The direction of Back and Forward in the apps' windows, from the
     * language the apps are given (framework_surface.cpp): the Back button's
     * arrow and the two directions of a touchpad swipe.
     */
    private static native boolean nativeNavigation(boolean rightToLeft, boolean hebrew);

    /** Whether Back is to the right (a right-to-left interface). */
    private static boolean backToTheRight;

    static boolean backToTheRight() {
        return backToTheRight;
    }

    /**
     * The device's locale list, as Settings' language list sets it on a
     * phone: the Windows user's display languages, in their order. A Hebrew
     * Windows gives he-IL (Android's iw/he), so layout follows Hebrew's
     * right-to-left direction, as on a phone set to Hebrew.
     */
    static LocaleList systemLocales() {
        String[] windows = nativeWindowsLanguages();
        String source = windows != null && windows.length > 0 ? windows[0] : "none";
        String[] names = windows != null && windows.length > 1
                ? java.util.Arrays.copyOfRange(windows, 1, windows.length) : new String[0];
        LocaleList locales = fromWindows(names);
        boolean rightToLeft = android.text.TextUtils.getLayoutDirectionFromLocale(locales.get(0))
                == android.view.View.LAYOUT_DIRECTION_RTL;
        System.err.print("ANDRODOS_LOCALES source=" + source + " windows=" + String.join(";", names)
                + " android=" + locales.toLanguageTags()
                + " layout=" + (rightToLeft ? "rtl" : "ltr") + "\n");  // one write
        backToTheRight = nativeNavigation(rightToLeft, "iw".equals(locales.get(0).getLanguage())
                || "he".equals(locales.get(0).getLanguage()));
        return locales;
    }

    /**
     * Windows language names to Android's locales: BCP 47 tags (he-IL,
     * zh-CN, sr-Latn-RS) as Locale.forLanguageTag reads them (Hebrew,
     * Indonesian and Yiddish keep the codes Android's resources use: iw, in,
     * ji); a sort suffix (de-DE_phoneb) is dropped; Windows' pseudo-locales
     * are Android's (qps-ploc: en-XA, qps-plocm: ar-XB). Unknown names and
     * repeats are skipped; with none left the list is en-US, the default of
     * an Android build.
     */
    static LocaleList fromWindows(String[] names) {
        java.util.List<java.util.Locale> out = new java.util.ArrayList<>();
        java.util.Set<String> seen = new java.util.HashSet<>();
        for (String name : names) {
            if (name == null) {
                continue;
            }
            String tag = name.trim();
            int sort = tag.indexOf('_');
            if (sort >= 0) {
                tag = tag.substring(0, sort);
            }
            if (tag.equalsIgnoreCase("qps-ploc")) {
                tag = "en-XA";
            } else if (tag.equalsIgnoreCase("qps-plocm")) {
                tag = "ar-XB";
            }
            java.util.Locale locale = java.util.Locale.forLanguageTag(tag);
            if (locale.getLanguage().isEmpty() || "und".equals(locale.getLanguage())) {
                continue;
            }
            if (seen.add(locale.toLanguageTag())) {
                out.add(locale);
            }
        }
        if (out.isEmpty()) {
            out.add(java.util.Locale.US);
        }
        return new LocaleList(out.toArray(new java.util.Locale[0]));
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
