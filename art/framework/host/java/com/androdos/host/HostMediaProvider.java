// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;

/**
 * The {@code media} authority without a media index. AndroDos has no
 * MediaProvider yet: scan requests ({@code MediaStore.scanFile}, which the
 * framework's FileSystemProvider sends after writing a document) are
 * answered with no media URI, as MediaProvider does for a file it does not
 * index; queries find nothing; nothing can be inserted, changed or opened.
 */
public final class HostMediaProvider extends ContentProvider {
    static final String AUTHORITY = "media";

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public Bundle call(String method, String arg, Bundle extras) {
        HostLog.record("media.call " + method);
        return new Bundle();
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
        HostLog.record("media.query " + uri);
        return null;
    }

    @Override
    public String getType(Uri uri) {
        return null;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        HostLog.record("media.insert " + uri);
        return null;
    }

    @Override
    public int delete(Uri uri, String selection, String[] selectionArgs) {
        return 0;
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        return 0;
    }
}
