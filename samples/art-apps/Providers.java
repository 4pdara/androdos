// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;

import java.io.File;

/**
 * The app's providers start before its code, the highest android:initOrder
 * first (scripts/apps-windows-tests.py). With files/stuck the last of them
 * waits for ever, as an app that waits for itself: it never has a window.
 */
public class Providers extends ContentProvider {
    static String order = "";

    public static final class First extends Providers {}

    public static final class Later extends Providers {}

    public static final class AlsoLater extends Providers {
        @Override public boolean onCreate() {
            super.onCreate();
            while (new File(getContext().getFilesDir(), "stuck").exists()) {
                try {
                    Thread.sleep(3600000);
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                }
            }
            return true;
        }
    }

    @Override public boolean onCreate() {
        order += getClass().getSimpleName() + " ";
        return true;
    }

    @Override public Cursor query(Uri uri, String[] projection, String selection, String[] arguments, String sort) {
        return null;
    }

    @Override public String getType(Uri uri) {
        return null;
    }

    @Override public Uri insert(Uri uri, ContentValues values) {
        return null;
    }

    @Override public int delete(Uri uri, String selection, String[] arguments) {
        return 0;
    }

    @Override public int update(Uri uri, ContentValues values, String selection, String[] arguments) {
        return 0;
    }
}
