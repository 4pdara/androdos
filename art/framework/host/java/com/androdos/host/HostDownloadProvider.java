// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.DownloadManager;
import android.content.ContentProvider;
import android.content.ContentUris;
import android.content.ContentValues;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.database.Cursor;
import android.database.sqlite.SQLiteDatabase;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.provider.Downloads;
import android.provider.OpenableColumns;
import android.webkit.MimeTypeMap;
import android.webkit.URLUtil;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * The downloads provider ({@code downloads} authority, DownloadProvider on a
 * device), which the original DownloadManager works on: rows it inserts are
 * downloaded one after another over HTTP or HTTPS, with its columns telling
 * the state, and {@code ACTION_DOWNLOAD_COMPLETE} at the end. The rows are in
 * {@code .androdos/downloads.db} of the app's data, so an app finds its
 * downloads again in the next run, and what was not finished starts over then.
 *
 * <p>A download goes where the app said, inside its own storage; without a
 * place, to {@code .androdos/downloads}. What lands in a public folder is
 * copied for the Windows user as any other file of the app
 * ({@link HostPublicFiles}). It waits while there is no network, and for an
 * unmetered one when the app asked for that. There is no progress
 * notification.
 */
final class HostDownloadProvider extends ContentProvider {
    static final String AUTHORITY = "downloads";
    private static final String TABLE = "downloads";
    private static final int MAX_REDIRECTS = 5;  // DownloadThread's
    private static final int MAX_ATTEMPTS = 5;
    private static final int TIMEOUT_MILLIS = 20000;
    private static final long WAIT_MILLIS = 3000;
    private static final String HEADERS = "headers";  // "Name: value" lines
    private static final String[] TEXT = {Downloads.Impl.COLUMN_URI, Downloads.Impl.COLUMN_FILE_NAME_HINT, Downloads.Impl._DATA,
            Downloads.Impl.COLUMN_MIME_TYPE, Downloads.Impl.COLUMN_NOTIFICATION_PACKAGE, Downloads.Impl.COLUMN_TITLE,
            Downloads.Impl.COLUMN_DESCRIPTION, Downloads.Impl.COLUMN_MEDIAPROVIDER_URI, HEADERS};
    private static final String[] NUMBERS = {Downloads.Impl.COLUMN_DESTINATION, Downloads.Impl.COLUMN_VISIBILITY,
            Downloads.Impl.COLUMN_CONTROL, Downloads.Impl.COLUMN_STATUS, Downloads.Impl.COLUMN_LAST_MODIFICATION,
            Downloads.Impl.COLUMN_TOTAL_BYTES, Downloads.Impl.COLUMN_CURRENT_BYTES, Downloads.Impl.COLUMN_IS_PUBLIC_API,
            Downloads.Impl.COLUMN_ALLOWED_NETWORK_TYPES, Downloads.Impl.COLUMN_ALLOW_ROAMING, Downloads.Impl.COLUMN_ALLOW_METERED,
            Downloads.Impl.COLUMN_IS_VISIBLE_IN_DOWNLOADS_UI, Downloads.Impl.COLUMN_DELETED, Downloads.Impl.COLUMN_MEDIA_SCANNED,
            Downloads.Impl.COLUMN_ALLOW_WRITE, Downloads.Impl.COLUMN_FLAGS};
    /** The names DownloadManager's own columns have in the table (DownloadProvider's projection map). */
    private static final Map<String, String> NAMES = new HashMap<>();
    static {
        NAMES.put(DownloadManager.COLUMN_LOCAL_FILENAME, Downloads.Impl._DATA);
        NAMES.put(DownloadManager.COLUMN_MEDIA_TYPE, Downloads.Impl.COLUMN_MIME_TYPE);
        NAMES.put(DownloadManager.COLUMN_TOTAL_SIZE_BYTES, Downloads.Impl.COLUMN_TOTAL_BYTES);
        NAMES.put(DownloadManager.COLUMN_LAST_MODIFIED_TIMESTAMP, Downloads.Impl.COLUMN_LAST_MODIFICATION);
        NAMES.put(DownloadManager.COLUMN_BYTES_DOWNLOADED_SO_FAR, Downloads.Impl.COLUMN_CURRENT_BYTES);
        NAMES.put(DownloadManager.COLUMN_LOCAL_URI, "'placeholder'");
        NAMES.put(DownloadManager.COLUMN_REASON, "'placeholder'");
        NAMES.put(OpenableColumns.DISPLAY_NAME, Downloads.Impl.COLUMN_TITLE);
        NAMES.put(OpenableColumns.SIZE, Downloads.Impl.COLUMN_TOTAL_BYTES);
    }

    private SQLiteDatabase db;
    private File own;
    private final List<Long> queue = new ArrayList<>();
    private Thread worker;

    @Override
    public boolean onCreate() {
        return true;
    }

    /** Opened when the app first uses it, then what the last run left goes on. */
    private synchronized SQLiteDatabase db() {
        if (db != null) {
            return db;
        }
        ApplicationInfo app = HostActivityLauncher.applicationInfo();
        File host = new File(app.dataDir, ".androdos");
        own = new File(host, "downloads");
        host.mkdirs();
        SQLiteDatabase opened = SQLiteDatabase.openOrCreateDatabase(new File(host, "downloads.db"), null);
        StringBuilder columns = new StringBuilder("_id INTEGER PRIMARY KEY AUTOINCREMENT");
        for (String column : TEXT) {
            columns.append(", ").append(column).append(" TEXT");
        }
        for (String column : NUMBERS) {
            columns.append(", ").append(column).append(" INTEGER NOT NULL DEFAULT 0");
        }
        opened.execSQL("CREATE TABLE IF NOT EXISTS " + TABLE + " (" + columns + ")");
        db = opened;
        try (Cursor unfinished = opened.query(TABLE, new String[] {"_id"}, "status < 200", null, null, null, "_id")) {
            while (unfinished.moveToNext()) {
                start(unfinished.getLong(0));
            }
        }
        return db;
    }

    private static final Set<String> COLUMNS = new HashSet<>();
    static {
        java.util.Collections.addAll(COLUMNS, TEXT);
        java.util.Collections.addAll(COLUMNS, NUMBERS);
        COLUMNS.add("_id");
    }

    /** The row an address names, as a condition; null for all rows. */
    private static String row(Uri uri) {
        List<String> path = uri.getPathSegments();
        if (path.isEmpty() || !path.get(0).endsWith("downloads") && !path.get(0).equals("download")) {
            throw new IllegalArgumentException("Unknown URI: " + uri);
        }
        return path.size() < 2 ? null : "_id = " + Long.parseLong(path.get(1));
    }

    private static String where(Uri uri, String selection) {
        String row = row(uri);
        return row == null ? selection : selection == null || selection.isEmpty() ? row : row + " AND (" + selection + ")";
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] args, String order) {
        String[] asked = projection;
        if (asked == null) {
            asked = COLUMNS.toArray(new String[0]);
        }
        String[] columns = new String[asked.length];
        for (int i = 0; i < asked.length; i++) {
            String name = NAMES.get(asked[i]);
            if (name == null && !COLUMNS.contains(asked[i])) {
                throw new IllegalArgumentException("Invalid column " + asked[i]);
            }
            columns[i] = name == null ? asked[i] : name + " AS " + asked[i];
        }
        Cursor cursor = db().query(TABLE, columns, where(uri, selection), args, null, null, order);
        cursor.setNotificationUri(getContext().getContentResolver(), uri);
        return cursor;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        row(uri);
        int destination = values.getAsInteger(Downloads.Impl.COLUMN_DESTINATION) == null ? Downloads.Impl.DESTINATION_CACHE_PARTITION_PURGEABLE
                : values.getAsInteger(Downloads.Impl.COLUMN_DESTINATION);
        boolean made = destination == Downloads.Impl.DESTINATION_NON_DOWNLOADMANAGER_DOWNLOAD;  // addCompletedDownload
        if (!made && !HostPermissions.holds(android.Manifest.permission.INTERNET, android.os.Process.myUid())) {
            throw new SecurityException("Neither user " + android.os.Process.myUid() + " nor current process has android.permission.INTERNET.");
        }
        ContentValues row = new ContentValues();
        StringBuilder headers = new StringBuilder();
        for (Map.Entry<String, Object> value : values.valueSet()) {
            String name = value.getKey();
            if (name.startsWith(Downloads.Impl.RequestHeaders.INSERT_KEY_PREFIX)) {
                headers.append(String.valueOf(value.getValue()).replace('\r', ' ').replace('\n', ' ')).append('\n');
            } else if (COLUMNS.contains(name) && !"_id".equals(name) && !HEADERS.equals(name)) {
                putInto(row, name, value.getValue());
            }
        }
        row.put(HEADERS, headers.toString());
        if (destination == Downloads.Impl.DESTINATION_FILE_URI) {
            writable(new File(String.valueOf(Uri.parse(values.getAsString(Downloads.Impl.COLUMN_FILE_NAME_HINT)).getPath())));
        }
        if (!made) {
            row.put(Downloads.Impl.COLUMN_STATUS, Downloads.Impl.STATUS_PENDING);
            row.put(Downloads.Impl.COLUMN_TOTAL_BYTES, -1);
            row.put(Downloads.Impl.COLUMN_CURRENT_BYTES, 0);
            row.remove(Downloads.Impl._DATA);
        }
        if (row.getAsString(Downloads.Impl.COLUMN_TITLE) == null) {
            row.put(Downloads.Impl.COLUMN_TITLE, "");  // named once the server answered
        }
        if (row.getAsString(Downloads.Impl.COLUMN_DESCRIPTION) == null) {
            row.put(Downloads.Impl.COLUMN_DESCRIPTION, "");
        }
        row.put(Downloads.Impl.COLUMN_LAST_MODIFICATION, System.currentTimeMillis());
        long id = db().insert(TABLE, null, row);
        if (id < 0) {
            return null;
        }
        HostLog.record("download.insert " + id);
        changed(id);
        if (!made) {
            start(id);
        }
        return ContentUris.withAppendedId(Downloads.Impl.CONTENT_URI, id);
    }

    private static void putInto(ContentValues row, String name, Object value) {
        if (value instanceof Boolean) {
            row.put(name, (Boolean) value ? 1 : 0);
        } else if (value instanceof Number) {
            row.put(name, ((Number) value).longValue());
        } else if (value != null) {
            row.put(name, value.toString());
        }
    }

    /** DownloadProvider.checkFileUriDestination: a place in the shared storage or the app's own data. */
    private static void writable(File file) {
        try {
            String path = file.getCanonicalPath();
            for (File root : new File[] {Environment.getExternalStorageDirectory(), new File(HostActivityLauncher.applicationInfo().dataDir)}) {
                if (path.startsWith(root.getCanonicalPath() + "/")) {
                    return;
                }
            }
        } catch (IOException e) {
            HostLog.record("download.destination " + e);
        }
        throw new SecurityException("Destination must be on external storage: " + file);
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] args) {
        ContentValues row = new ContentValues();
        for (Map.Entry<String, Object> value : values.valueSet()) {
            if (COLUMNS.contains(value.getKey()) && !"_id".equals(value.getKey())) {
                if (value.getValue() == null) {
                    row.putNull(value.getKey());
                } else {
                    putInto(row, value.getKey(), value.getValue());
                }
            }
        }
        List<Long> ids = ids(uri, selection, args);
        for (long id : ids) {
            db().update(TABLE, row, "_id = " + id, null);
            if (row.containsKey(Downloads.Impl.COLUMN_STATUS) && row.getAsInteger(Downloads.Impl.COLUMN_STATUS) == Downloads.Impl.STATUS_PENDING) {
                start(id);  // DownloadManager.restartDownload
            }
            changed(id);
        }
        return ids.size();
    }

    private List<Long> ids(Uri uri, String selection, String[] args) {
        List<Long> ids = new ArrayList<>();
        try (Cursor cursor = db().query(TABLE, new String[] {"_id"}, where(uri, selection), args, null, null, null)) {
            while (cursor.moveToNext()) {
                ids.add(cursor.getLong(0));
            }
        }
        return ids;
    }

    /** DownloadManager.remove: the download stops, and its file goes with it. */
    @Override
    public int delete(Uri uri, String selection, String[] args) {
        List<Long> ids = ids(uri, selection, args);
        for (long id : ids) {
            String path = text(id, Downloads.Impl._DATA);
            db().delete(TABLE, "_id = " + id, null);
            if (path != null) {
                new File(path).delete();
                HostPublicFiles.pending(path, false);
            }
            changed(id);
        }
        HostLog.record("download.delete " + ids.size());
        return ids.size();
    }

    private String text(long id, String column) {
        try (Cursor cursor = db().query(TABLE, new String[] {column}, "_id = " + id, null, null, null, null)) {
            return cursor.moveToFirst() ? cursor.getString(0) : null;
        }
    }

    @Override
    public String getType(Uri uri) {
        String row = row(uri);
        return row == null ? "vnd.android.cursor.dir/download" : text(ContentUris.parseId(uri), Downloads.Impl.COLUMN_MIME_TYPE);
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        String path = row(uri) == null ? null : text(ContentUris.parseId(uri), Downloads.Impl._DATA);
        if (path == null) {
            throw new FileNotFoundException("No file for " + uri);
        }
        return ParcelFileDescriptor.open(new File(path), ParcelFileDescriptor.parseMode(mode));
    }

    /** Request.setDestinationInExternalPublicDir lets the provider make the folder. */
    @Override
    public Bundle call(String method, String arg, Bundle extras) {
        if (Downloads.CALL_CREATE_EXTERNAL_PUBLIC_DIR.equals(method)) {
            String type = extras == null ? null : extras.getString(Downloads.DIR_TYPE);
            if (!Environment.isStandardDirectory(type)) {
                throw new IllegalStateException("Not one of standard directories: " + type);
            }
            File directory = Environment.getExternalStoragePublicDirectory(type);
            if (!directory.isDirectory() && !directory.mkdirs()) {
                throw new IllegalStateException("Unable to create directory: " + directory.getAbsolutePath());
            }
        }
        return null;
    }

    private void changed(long id) {
        for (Uri base : new Uri[] {Downloads.Impl.CONTENT_URI, Downloads.Impl.ALL_DOWNLOADS_CONTENT_URI}) {
            getContext().getContentResolver().notifyChange(ContentUris.withAppendedId(base, id), null);
        }
    }

    // ---- The downloads, one at a time.

    private void start(long id) {
        synchronized (queue) {
            if (!queue.contains(id)) {
                queue.add(id);
            }
            queue.notifyAll();
            if (worker == null) {
                worker = new Thread(new Runnable() {
                    @Override public void run() {
                        work();
                    }
                }, "AndroDos downloads");
                worker.setDaemon(true);
                worker.start();
            }
        }
    }

    private void work() {
        while (true) {
            long id;
            synchronized (queue) {
                while (queue.isEmpty()) {
                    try {
                        queue.wait();
                    } catch (InterruptedException e) {
                        return;
                    }
                }
                id = queue.get(0);
            }
            try {
                download(id);
            } catch (InterruptedException e) {
                return;
            } catch (RuntimeException e) {  // never the app's failure
                HostLog.record("download.failed " + id + " " + e);
                finish(id, Downloads.Impl.STATUS_UNKNOWN_ERROR);
            }
            synchronized (queue) {
                queue.remove(id);
            }
        }
    }

    private boolean set(long id, Object... namesAndValues) {
        ContentValues values = new ContentValues();
        for (int i = 0; i < namesAndValues.length; i += 2) {
            putInto(values, (String) namesAndValues[i], namesAndValues[i + 1]);
        }
        values.put(Downloads.Impl.COLUMN_LAST_MODIFICATION, System.currentTimeMillis());
        boolean there = db().update(TABLE, values, "_id = " + id, null) > 0;
        if (there) {
            changed(id);
        }
        return there;
    }

    private void finish(long id, int status) {
        String path = text(id, Downloads.Impl._DATA);
        if (path != null) {
            if (status != Downloads.Impl.STATUS_SUCCESS) {
                new File(path).delete();
            }
            HostPublicFiles.pending(path, false);
        }
        if (!set(id, Downloads.Impl.COLUMN_STATUS, status)) {
            return;  // removed meanwhile
        }
        HostLog.record("download.finish " + id + " status=" + status);
        Intent done = new Intent(DownloadManager.ACTION_DOWNLOAD_COMPLETE).setPackage(HostActivityLauncher.packageName());
        done.putExtra(DownloadManager.EXTRA_DOWNLOAD_ID, id);
        HostBroadcasts.deliver(done, null, null, null, 0, null, null);
    }

    /** An error that ends a download with this status. */
    private static final class Stop extends IOException {
        final int status;

        Stop(int status) {
            super("status " + status);
            this.status = status;
        }
    }

    private void download(long id) throws InterruptedException {
        for (int attempt = 1; ; attempt++) {
            if (!await(id)) {
                return;
            }
            try {
                if (transfer(id)) {
                    finish(id, Downloads.Impl.STATUS_SUCCESS);
                }
                return;
            } catch (Stop e) {
                finish(id, e.status);
                return;
            } catch (IOException e) {
                HostLog.record("download.attempt " + id + " " + attempt + " " + e.getClass().getSimpleName());
                if (attempt >= MAX_ATTEMPTS) {
                    finish(id, Downloads.Impl.STATUS_HTTP_DATA_ERROR);
                    return;
                }
                if (!set(id, Downloads.Impl.COLUMN_STATUS, Downloads.Impl.STATUS_WAITING_TO_RETRY)) {
                    return;
                }
                Thread.sleep(WAIT_MILLIS * attempt);
            }
        }
    }

    /** Waits for a network the app allows; false when the download was removed. */
    private boolean await(long id) throws InterruptedException {
        int told = 0;
        while (true) {
            String metered = text(id, Downloads.Impl.COLUMN_ALLOW_METERED);
            if (metered == null) {
                return false;
            }
            HostNetwork.State network = HostNetwork.now();
            int waits = !network.connected() ? Downloads.Impl.STATUS_WAITING_FOR_NETWORK
                    : network.metered() && "0".equals(metered) ? Downloads.Impl.STATUS_QUEUED_FOR_WIFI : 0;
            if (waits == 0) {
                return true;
            }
            if (waits != told) {
                set(id, Downloads.Impl.COLUMN_STATUS, waits);
                told = waits;
            }
            Thread.sleep(WAIT_MILLIS);
        }
    }

    private HttpURLConnection connect(long id, String address) throws IOException {
        String headers = text(id, HEADERS);
        for (int redirects = 0; redirects <= MAX_REDIRECTS; redirects++) {
            URL url;
            try {
                url = new URL(address);
            } catch (java.net.MalformedURLException e) {
                throw new Stop(Downloads.Impl.STATUS_BAD_REQUEST);
            }
            if (!"http".equals(url.getProtocol()) && !"https".equals(url.getProtocol())) {
                throw new Stop(Downloads.Impl.STATUS_BAD_REQUEST);
            }
            HttpURLConnection connection = (HttpURLConnection) url.openConnection();
            connection.setInstanceFollowRedirects(false);
            connection.setConnectTimeout(TIMEOUT_MILLIS);
            connection.setReadTimeout(TIMEOUT_MILLIS);
            for (String header : headers == null ? new String[0] : headers.split("\n")) {
                int colon = header.indexOf(':');
                if (colon > 0) {
                    connection.addRequestProperty(header.substring(0, colon).trim(), header.substring(colon + 1).trim());
                }
            }
            connection.setRequestProperty("Accept-Encoding", "identity");
            int code = connection.getResponseCode();
            switch (code) {
                case 200:
                    return connection;
                case 301:
                case 302:
                case 303:
                case 307:
                case 308:
                    String location = connection.getHeaderField("Location");
                    connection.disconnect();
                    if (location == null) {
                        throw new Stop(Downloads.Impl.STATUS_UNHANDLED_REDIRECT);
                    }
                    address = new URL(url, location).toString();
                    break;
                case 500:
                case 503:
                    connection.disconnect();
                    throw new IOException("status " + code);  // tried again
                default:
                    connection.disconnect();
                    throw new Stop(code >= 400 && code < 600 ? code : Downloads.Impl.STATUS_UNHANDLED_HTTP_CODE);
            }
        }
        throw new Stop(Downloads.Impl.STATUS_TOO_MANY_REDIRECTS);
    }

    /** False when the app removed the download meanwhile. */
    private boolean transfer(long id) throws IOException {
        String address = text(id, Downloads.Impl.COLUMN_URI);
        if (address == null) {
            return false;
        }
        HttpURLConnection connection = connect(id, address);
        String path = null;
        try {
            String type = connection.getContentType();
            type = type == null ? null : type.split(";")[0].trim();
            String wanted = text(id, Downloads.Impl.COLUMN_MIME_TYPE);
            path = text(id, Downloads.Impl._DATA);
            File file = path != null ? new File(path) : place(id, address, connection.getHeaderField("Content-Disposition"), type);
            path = file.getPath();
            HostPublicFiles.pending(path, true);
            long total = connection.getContentLengthLong();
            if (total > 0 && total > file.getParentFile().getUsableSpace()) {
                throw new Stop(Downloads.Impl.STATUS_INSUFFICIENT_SPACE_ERROR);
            }
            String title = text(id, Downloads.Impl.COLUMN_TITLE);
            if (!set(id, Downloads.Impl.COLUMN_STATUS, Downloads.Impl.STATUS_RUNNING, Downloads.Impl._DATA, path,
                    Downloads.Impl.COLUMN_MIME_TYPE, wanted != null ? wanted : type == null ? "application/octet-stream" : type,
                    Downloads.Impl.COLUMN_TITLE, title == null || title.isEmpty() ? file.getName() : title,
                    Downloads.Impl.COLUMN_TOTAL_BYTES, total, Downloads.Impl.COLUMN_CURRENT_BYTES, 0)) {
                file.delete();
                HostPublicFiles.pending(path, false);
                return false;
            }
            return copy(id, connection.getInputStream(), file, total);
        } finally {
            connection.disconnect();
        }
    }

    private boolean copy(long id, InputStream in, File file, long total) throws IOException {
        long received = 0;
        long told = SystemClock.elapsedRealtime();
        byte[] buffer = new byte[64 * 1024];
        FileOutputStream out;
        try {
            out = new FileOutputStream(file);
        } catch (IOException e) {
            HostLog.record("download.file " + e);
            throw new Stop(Downloads.Impl.STATUS_FILE_ERROR);
        }
        try {
            for (int length = in.read(buffer); length >= 0; length = in.read(buffer)) {
                try {
                    out.write(buffer, 0, length);
                } catch (IOException e) {
                    HostLog.record("download.file " + e);
                    throw new Stop(Downloads.Impl.STATUS_FILE_ERROR);
                }
                received += length;
                long now = SystemClock.elapsedRealtime();
                if (now - told >= 500) {
                    told = now;
                    if (!set(id, Downloads.Impl.COLUMN_CURRENT_BYTES, received)) {
                        out.close();
                        file.delete();
                        HostPublicFiles.pending(file.getPath(), false);
                        return false;
                    }
                }
            }
        } finally {
            out.close();
        }
        if (total >= 0 && received != total) {
            throw new IOException("received " + received + " of " + total);
        }
        return set(id, Downloads.Impl.COLUMN_CURRENT_BYTES, received, Downloads.Impl.COLUMN_TOTAL_BYTES, received);
    }

    /** Helpers.generateSaveFile: the app's place, or one of the host's, with a number when the name is taken. */
    private File place(long id, String address, String disposition, String type) throws IOException {
        String hint = text(id, Downloads.Impl.COLUMN_FILE_NAME_HINT);
        File file;
        if (hint != null && String.valueOf(Downloads.Impl.DESTINATION_FILE_URI).equals(text(id, Downloads.Impl.COLUMN_DESTINATION))) {
            file = new File(String.valueOf(Uri.parse(hint).getPath()));
        } else {
            String name = URLUtil.guessFileName(address, disposition, type);
            if (name.indexOf('.') < 0 && type != null && MimeTypeMap.getSingleton().getExtensionFromMimeType(type) != null) {
                name += "." + MimeTypeMap.getSingleton().getExtensionFromMimeType(type);
            }
            file = new File(own, name.replace('/', '_'));
        }
        File directory = file.getParentFile();
        if (directory == null || !directory.isDirectory() && !directory.mkdirs()) {
            throw new Stop(Downloads.Impl.STATUS_FILE_ERROR);
        }
        String name = file.getName();
        int dot = name.lastIndexOf('.');
        for (int i = 1; file.exists(); i++) {
            file = new File(directory, (dot <= 0 ? name : name.substring(0, dot)) + "-" + i + (dot <= 0 ? "" : name.substring(dot)));
        }
        return file;
    }
}
