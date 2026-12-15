// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;

import java.util.Collections;
import java.util.Map;
import java.util.TreeMap;

/**
 * The system settings provider ({@code settings} authority), which runs in
 * system_server on a device. The original {@code Settings.NameValueCache} reads
 * through {@link #call}. A {@code GET_*} of a setting AndroDos does not
 * define answers "unset" and the caller uses its own default. The defined
 * ones are AOSP's own defaults (SettingsProvider res/values/defaults.xml,
 * android-16.0.0_r1), loaded the way its DatabaseHelper loads them: a fixed
 * display brightness of def_screen_brightness (102 of 255) in manual mode
 * (def_screen_brightness_automatic_mode false). The brightness-reading apps
 * (Aves, through Flutter's screen brightness plugin) need it: an unset
 * screen_brightness throws SettingNotFoundException. An app may not write
 * system settings through this path: {@code PUT_*} and {@code DELETE_*} are
 * refused.
 */
final class HostSettingsProvider extends ContentProvider {
    static final String AUTHORITY = "settings";
    private final Map<String, String> global = Collections.synchronizedMap(new TreeMap<String, String>());
    private final Map<String, String> secure = Collections.synchronizedMap(new TreeMap<String, String>());
    private final Map<String, String> system = Collections.synchronizedMap(new TreeMap<String, String>());

    @Override
    public boolean onCreate() {
        system.put("screen_brightness", "102");
        system.put("screen_brightness_mode", "0");
        return true;
    }

    @Override
    public Bundle call(String method, String name, Bundle extras) {
        HostLog.record("settings.call " + method + " " + name);
        Map<String, String> table;
        if ("GET_global".equals(method)) {
            table = global;
        } else if ("GET_secure".equals(method)) {
            table = secure;
        } else if ("GET_system".equals(method)) {
            table = system;
        } else if ("GET_config".equals(method)) {
            table = null;
        } else if (method != null && (method.startsWith("PUT_") || method.startsWith("DELETE_")
                || method.startsWith("RESET_") || method.startsWith("SET_ALL_"))) {
            throw new SecurityException("AndroDos does not let apps change system settings");
        } else {
            return null;
        }
        Bundle result = new Bundle();
        result.putString("value", table == null ? null : table.get(name));
        return result;
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
        HostLog.record("settings.query " + uri);
        return null;
    }

    @Override
    public String getType(Uri uri) {
        return null;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new SecurityException("AndroDos does not let apps change system settings");
    }

    @Override
    public int delete(Uri uri, String selection, String[] selectionArgs) {
        throw new SecurityException("AndroDos does not let apps change system settings");
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        throw new SecurityException("AndroDos does not let apps change system settings");
    }
}
