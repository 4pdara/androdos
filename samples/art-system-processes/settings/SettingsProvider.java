// SPDX-License-Identifier: Apache-2.0
package com.androdos.settingsfixture;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.Process;

/** Rows about the call: who the platform says asks, and which process answers. */
public class SettingsProvider extends ContentProvider {
    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] arguments, String order) {
        MatrixCursor rows = new MatrixCursor(new String[] {"key", "value"});
        rows.addRow(new Object[] {"answer", "42"});
        rows.addRow(new Object[] {"caller", getCallingPackage()});
        rows.addRow(new Object[] {"caller_uid", String.valueOf(Binder.getCallingUid())});
        rows.addRow(new Object[] {"pid", String.valueOf(Process.myPid())});
        rows.addRow(new Object[] {"uid", String.valueOf(Process.myUid())});
        return rows;
    }

    @Override
    public Bundle call(String method, String argument, Bundle extras) {
        Bundle result = new Bundle();
        result.putString("value", method + ":" + argument + ":" + getCallingPackage());
        return result;
    }

    @Override
    public String getType(Uri uri) {
        return "vnd.android.cursor.dir/vnd.androdos.setting";
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        return Uri.withAppendedPath(uri, "written");
    }

    @Override
    public int delete(Uri uri, String selection, String[] arguments) {
        return 0;
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] arguments) {
        return 0;
    }
}
