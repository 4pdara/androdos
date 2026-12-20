// SPDX-License-Identifier: Apache-2.0
package com.androdos.systemfixture;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.pm.ApplicationInfo;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;

// The system fixture's content provider (art/framework/SYSTEM-APPS.md),
// queried by another package as apps query GSF's
// content://com.google.android.gsf.gservices: key and value rows, optionally
// only the keys named in the selection arguments.
public class ConfigProvider extends ContentProvider {
    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
        String[][] rows = {
            {"answer", "42"},
            {"package", getContext().getPackageName()},
            {"system", String.valueOf((getContext().getApplicationInfo().flags & ApplicationInfo.FLAG_SYSTEM) != 0)},
            {"path", uri.getPath()},
        };
        MatrixCursor cursor = new MatrixCursor(new String[] {"key", "value"});
        for (String[] row : rows) {
            boolean wanted = selectionArgs == null || selectionArgs.length == 0;
            for (int i = 0; !wanted && i < selectionArgs.length; i++) {
                wanted = row[0].equals(selectionArgs[i]);
            }
            if (wanted) {
                cursor.addRow(row);
            }
        }
        return cursor;
    }

    @Override
    public String getType(Uri uri) {
        return "vnd.android.cursor.dir/vnd.androdos.config";
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException("read-only");
    }

    @Override
    public int delete(Uri uri, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException("read-only");
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException("read-only");
    }
}
