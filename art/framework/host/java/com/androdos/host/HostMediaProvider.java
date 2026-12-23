// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.ContentProvider;
import android.content.ContentUris;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.sqlite.SQLiteDatabase;
import android.database.sqlite.SQLiteQueryBuilder;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.os.ParcelFileDescriptor;
import android.provider.MediaStore;
import android.provider.MediaStore.MediaColumns;
import android.webkit.MimeTypeMap;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/**
 * The {@code media} authority (MediaStore) over the app's own shared storage
 * ({@code /storage/emulated/0}): the images, videos, audio files and
 * downloads there, with their names, types, sizes, dates and folders. An app
 * can add an entry and write its file ({@code MediaStore.Downloads}: how apps
 * save since Android 10), read, change and delete it. The index is in memory
 * and brought up to date with the folder before every query, so files the user
 * put there from Windows are found too. Not read from the files themselves:
 * durations, artists, albums and picture sizes (null); albums, artists,
 * playlists and thumbnails tables are empty. Scan requests
 * ({@code MediaStore.scanFile}) answer the file's entry.
 *
 * <p>The internal volume has the device's own alarms, ringtones and
 * notification sounds ({@link HostSounds}), to read only. In the app's storage
 * the folders Alarms, Notifications, Ringtones and their like say what an
 * audio file is for, as on a phone; every other one is music.
 */
public final class HostMediaProvider extends ContentProvider {
    static final String AUTHORITY = "media";
    private static final String STORAGE = "/storage/emulated/0";
    private static final int MOST = 20000;
    private SQLiteDatabase index;

    @Override
    public boolean onCreate() {
        return true;
    }

    private SQLiteDatabase index() {
        if (index == null) {
            index = SQLiteDatabase.create(null);
            for (String table : new String[] {"files", "internal"}) {
                index.execSQL("CREATE TABLE " + table + " (_id INTEGER PRIMARY KEY AUTOINCREMENT, _data TEXT UNIQUE, _display_name TEXT, title TEXT, title_key TEXT,"
                    + " mime_type TEXT, media_type INTEGER, _size INTEGER, date_added INTEGER, date_modified INTEGER, datetaken INTEGER,"
                    + " relative_path TEXT, bucket_display_name TEXT, bucket_id INTEGER, is_pending INTEGER DEFAULT 0, is_trashed INTEGER DEFAULT 0,"
                    + " is_favorite INTEGER DEFAULT 0, is_download INTEGER DEFAULT 0, is_music INTEGER DEFAULT 0, volume_name TEXT, owner_package_name TEXT,"
                    + " width INTEGER, height INTEGER, orientation INTEGER, resolution TEXT, duration INTEGER, artist TEXT, album TEXT, album_artist TEXT,"
                    + " artist_id INTEGER, album_id INTEGER, track INTEGER, year INTEGER, composer TEXT, genre TEXT, description TEXT, document_id TEXT,"
                    + " original_document_id TEXT, instance_id TEXT, date_expires INTEGER, generation_added INTEGER DEFAULT 1,"
                    + " generation_modified INTEGER DEFAULT 1, parent INTEGER, format INTEGER, is_alarm INTEGER DEFAULT 0, is_notification INTEGER DEFAULT 0,"
                    + " is_ringtone INTEGER DEFAULT 0, is_podcast INTEGER DEFAULT 0, is_audiobook INTEGER DEFAULT 0, is_recording INTEGER DEFAULT 0,"
                    + " bookmark INTEGER, isprivate INTEGER, latitude REAL, longitude REAL, download_uri TEXT, referer_uri TEXT)");
            }
            for (int id = 1; id <= HostSounds.count(); id++) {
                File file = new File(HostSounds.path(id));
                if (file.isFile()) {
                    index.insert("internal", null, sound(id, file));
                }
            }
        }
        return index;
    }

    private static String type(String name) {
        int dot = name.lastIndexOf('.');
        String type = dot < 0 ? null
                : MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substring(dot + 1).toLowerCase(Locale.ROOT));
        return type != null ? type : "application/octet-stream";
    }

    private static int kind(String type) {
        return type.startsWith("image/") ? MediaStore.Files.FileColumns.MEDIA_TYPE_IMAGE
                : type.startsWith("video/") ? MediaStore.Files.FileColumns.MEDIA_TYPE_VIDEO
                : type.startsWith("audio/") ? MediaStore.Files.FileColumns.MEDIA_TYPE_AUDIO
                : MediaStore.Files.FileColumns.MEDIA_TYPE_NONE;
    }

    private static ContentValues sound(int id, File file) {
        int type = HostSounds.type(id);
        ContentValues values = new ContentValues();
        values.put("_id", id);
        values.put("_data", file.getPath());
        values.put("_display_name", file.getName());
        values.put("title", HostSounds.title(id));
        values.put("title_key", key(HostSounds.title(id)));
        values.put("mime_type", "audio/ogg");
        values.put("media_type", MediaStore.Files.FileColumns.MEDIA_TYPE_AUDIO);
        values.put("_size", file.length());
        values.put("duration", HostSounds.milliseconds(id));
        values.put("date_added", file.lastModified() / 1000);
        values.put("date_modified", file.lastModified() / 1000);
        values.put("is_alarm", type == android.media.RingtoneManager.TYPE_ALARM ? 1 : 0);
        values.put("is_notification", type == android.media.RingtoneManager.TYPE_NOTIFICATION ? 1 : 0);
        values.put("is_ringtone", type == android.media.RingtoneManager.TYPE_RINGTONE ? 1 : 0);
        values.put("volume_name", MediaStore.VOLUME_INTERNAL);
        return values;
    }

    /** What titles are sorted by (RingtoneManager asks for it). */
    private static String key(String title) {
        return title.trim().toLowerCase(Locale.ROOT);
    }

    /** The folders that say what an audio file is for (MediaProvider's FileUtils), and their columns. */
    private static final String[][] PURPOSES = {
        {Environment.DIRECTORY_ALARMS, "is_alarm"}, {Environment.DIRECTORY_NOTIFICATIONS, "is_notification"},
        {Environment.DIRECTORY_RINGTONES, "is_ringtone"}, {Environment.DIRECTORY_PODCASTS, "is_podcast"},
        {Environment.DIRECTORY_AUDIOBOOKS, "is_audiobook"}, {Environment.DIRECTORY_RECORDINGS, "is_recording"},
    };

    /** The columns of a file as it is now. */
    private static ContentValues columns(String path, File file, String type) {
        ContentValues values = new ContentValues();
        String inside = path.substring(STORAGE.length() + 1);
        int slash = inside.lastIndexOf('/');
        String folder = slash < 0 ? "/" : inside.substring(0, slash + 1);
        String name = inside.substring(slash + 1);
        int dot = name.lastIndexOf('.');
        String bucket = slash < 0 ? "0" : new File(folder).getName();
        int kind = kind(type);
        values.put("_data", path);
        values.put("_display_name", name);
        String title = dot > 0 ? name.substring(0, dot) : name;
        values.put("title", title);
        values.put("title_key", key(title));
        values.put("mime_type", type);
        values.put("media_type", kind);
        values.put("_size", file.length());
        values.put("date_modified", file.lastModified() / 1000);
        values.put("datetaken", file.lastModified());
        values.put("relative_path", folder);
        values.put("bucket_display_name", bucket);
        values.put("bucket_id", (STORAGE + "/" + folder).toLowerCase(Locale.ROOT).hashCode());
        values.put("is_download", folder.startsWith(Environment.DIRECTORY_DOWNLOADS + "/") ? 1 : 0);
        boolean music = kind == MediaStore.Files.FileColumns.MEDIA_TYPE_AUDIO;
        for (String[] purpose : PURPOSES) {
            boolean is = kind == MediaStore.Files.FileColumns.MEDIA_TYPE_AUDIO && folder.toLowerCase(Locale.ROOT)
                    .startsWith(purpose[0].toLowerCase(Locale.ROOT) + "/");
            values.put(purpose[1], is ? 1 : 0);
            music &= !is;
        }
        values.put("is_music", music ? 1 : 0);
        values.put("volume_name", MediaStore.VOLUME_EXTERNAL_PRIMARY);
        return values;
    }

    private void list(File folder, String path, List<String> found, int depth) {
        File[] children = depth > 12 ? null : folder.listFiles();
        if (children == null || new File(folder, ".nomedia").exists()) {
            return;
        }
        for (File child : children) {
            String name = child.getName();
            if (name.startsWith(".") || depth == 0 && name.equals("Android") || found.size() >= MOST) {
                continue;
            }
            if (child.isDirectory()) {
                list(child, path + "/" + name, found, depth + 1);
            } else {
                found.add(path + "/" + name);
            }
        }
    }

    /** Files that came, went or changed since the last query. */
    private void update() {
        SQLiteDatabase db = index();
        List<String> found = new ArrayList<>();
        list(new File(STORAGE), STORAGE, found, 0);
        Set<String> present = new HashSet<>(found);
        db.beginTransaction();
        try {
            Set<String> known = new HashSet<>();
            try (Cursor c = db.rawQuery("SELECT _id, _data, _size, date_modified, mime_type FROM files", null)) {
                while (c.moveToNext()) {
                    String path = c.getString(1);
                    if (!present.contains(path)) {
                        db.delete("files", "_id=?", new String[] {c.getString(0)});
                        continue;
                    }
                    known.add(path);
                    File file = new File(path);
                    if (file.length() != c.getLong(2) || file.lastModified() / 1000 != c.getLong(3)) {
                        db.update("files", columns(path, file, c.getString(4)), "_id=?", new String[] {c.getString(0)});
                    }
                }
            }
            for (String path : found) {
                if (!known.contains(path)) {
                    File file = new File(path);
                    ContentValues values = columns(path, file, type(path));
                    values.put("date_added", file.lastModified() / 1000);
                    db.insert("files", null, values);
                }
            }
            db.setTransactionSuccessful();
        } finally {
            db.endTransaction();
        }
    }

    /** The collection of a URI: images, video, audio, downloads or file; null for a table that is empty here. */
    private static String collection(Uri uri) {
        List<String> parts = uri.getPathSegments();
        if (parts.size() < 2) {
            return null;
        }
        String second = parts.get(1);
        switch (second) {
            case "file": case "downloads": return second;
            case "images": case "video": case "audio":
                return parts.size() > 2 && parts.get(2).equals("media") ? second : null;
            default: return null;
        }
    }

    /** The table of the URI's volume. */
    private static String table(Uri uri) {
        return internal(uri) ? "internal" : "files";
    }

    private static boolean internal(Uri uri) {
        return !uri.getPathSegments().isEmpty() && MediaStore.VOLUME_INTERNAL.equals(uri.getPathSegments().get(0));
    }

    private static String id(Uri uri) {
        String last = uri.getLastPathSegment();
        return last != null && last.matches("[0-9]{1,18}") && uri.getPathSegments().size() > 2 ? last : null;
    }

    private static String where(String collection) {
        switch (collection) {
            case "images": return "media_type=" + MediaStore.Files.FileColumns.MEDIA_TYPE_IMAGE;
            case "video": return "media_type=" + MediaStore.Files.FileColumns.MEDIA_TYPE_VIDEO;
            case "audio": return "media_type=" + MediaStore.Files.FileColumns.MEDIA_TYPE_AUDIO;
            case "downloads": return "is_download=1";
            default: return "1";
        }
    }

    @Override
    public synchronized Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
        Bundle extras = new Bundle();
        extras.putString(android.content.ContentResolver.QUERY_ARG_SQL_SELECTION, selection);
        extras.putStringArray(android.content.ContentResolver.QUERY_ARG_SQL_SELECTION_ARGS, selectionArgs);
        extras.putString(android.content.ContentResolver.QUERY_ARG_SQL_SORT_ORDER, sortOrder);
        return query(uri, projection, extras, null);
    }

    @Override
    public synchronized Cursor query(Uri uri, String[] projection, Bundle extras, android.os.CancellationSignal signal) {
        HostLog.record("media.query " + uri);
        if (!HostActivityLauncher.interactive()) {
            return null;  // the test modes have no shared storage
        }
        Bundle args = extras == null ? new Bundle() : extras;
        String collection = collection(uri);
        if (collection == null) {
            return new android.database.MatrixCursor(projection != null ? projection : new String[] {"_id"});
        }
        if (!internal(uri)) {
            update();
        }
        SQLiteQueryBuilder builder = new SQLiteQueryBuilder();
        builder.setTables(table(uri));
        builder.appendWhere(where(collection));
        String id = id(uri);
        if (id != null) {
            builder.appendWhere(" AND _id=" + id);
        } else if (args.getInt(MediaStore.QUERY_ARG_MATCH_PENDING, 0) == 0) {
            builder.appendWhere(" AND is_pending=0");
        }
        String order = args.getString(android.content.ContentResolver.QUERY_ARG_SQL_SORT_ORDER);
        String[] columns = args.getStringArray(android.content.ContentResolver.QUERY_ARG_SORT_COLUMNS);
        if (order == null && columns != null && columns.length > 0) {
            order = String.join(",", columns) + (args.getInt(android.content.ContentResolver.QUERY_ARG_SORT_DIRECTION, 0)
                    == android.content.ContentResolver.QUERY_SORT_DIRECTION_DESCENDING ? " DESC" : "");
        }
        String limit = args.containsKey(android.content.ContentResolver.QUERY_ARG_LIMIT)
                ? args.getInt(android.content.ContentResolver.QUERY_ARG_OFFSET, 0) + "," + args.getInt(android.content.ContentResolver.QUERY_ARG_LIMIT)
                : uri.getQueryParameter("limit");
        return builder.query(index(), projection, args.getString(android.content.ContentResolver.QUERY_ARG_SQL_SELECTION),
                args.getStringArray(android.content.ContentResolver.QUERY_ARG_SQL_SELECTION_ARGS),
                args.getString(android.content.ContentResolver.QUERY_ARG_SQL_GROUP_BY),
                args.getString(android.content.ContentResolver.QUERY_ARG_SQL_HAVING), order, limit);
    }

    /** One column of an entry the URI names, or null. */
    private String entry(Uri uri, String column) {
        String collection = collection(uri);
        String id = id(uri);
        if (collection == null || id == null) {
            return null;
        }
        try (Cursor c = index().rawQuery("SELECT " + column + " FROM " + table(uri) + " WHERE _id=" + id + " AND " + where(collection), null)) {
            return c.moveToFirst() ? c.getString(0) : null;
        }
    }

    // ---- Canonical URIs of audio (MediaProvider's: the title goes along, to find the sound again elsewhere).

    @Override
    public synchronized Uri canonicalize(Uri uri) {
        if ("1".equals(uri.getQueryParameter("canonical"))) {
            return uri;
        }
        String title = HostActivityLauncher.interactive() && "audio".equals(collection(uri)) ? entry(uri, "title") : null;
        return title == null || title.isEmpty() ? null : HostSounds.canonical(uri, title);
    }

    @Override
    public synchronized Uri uncanonicalize(Uri uri) {
        if (!"1".equals(uri.getQueryParameter("canonical"))) {
            return uri;
        }
        String title = uri.getQueryParameter(MediaStore.Audio.AudioColumns.TITLE);
        Uri plain = uri.buildUpon().clearQuery().build();
        if (!HostActivityLauncher.interactive() || !"audio".equals(collection(plain)) || id(plain) == null || title == null) {
            return null;
        }
        if (title.equals(entry(plain, "title"))) {
            return plain;
        }
        try (Cursor c = index().query(table(plain), new String[] {"_id"}, "title=? AND " + where("audio"), new String[] {title}, null, null, null)) {
            return c.moveToFirst() ? ContentUris.withAppendedId(ContentUris.removeId(plain), c.getLong(0)) : null;
        }
    }

    @Override
    public synchronized String getType(Uri uri) {
        return HostActivityLauncher.interactive() ? entry(uri, "mime_type") : null;
    }

    @Override
    public synchronized Uri insert(Uri uri, ContentValues given) {
        HostLog.record("media.insert " + uri);
        String collection = collection(uri);
        if (!HostActivityLauncher.interactive() || collection == null) {
            return null;
        }
        if (internal(uri)) {
            throw new UnsupportedOperationException("Writing to internal storage is not supported.");
        }
        ContentValues values = given == null ? new ContentValues() : given;
        String data = values.getAsString(MediaColumns.DATA);
        String name = values.getAsString(MediaColumns.DISPLAY_NAME);
        String type = values.getAsString(MediaColumns.MIME_TYPE);
        String folder = values.getAsString(MediaColumns.RELATIVE_PATH);
        if (data != null && data.startsWith(STORAGE + "/")) {
            String inside = data.substring(STORAGE.length() + 1);
            int slash = inside.lastIndexOf('/');
            folder = slash < 0 ? "" : inside.substring(0, slash);
            name = inside.substring(slash + 1);
        }
        if (folder == null || folder.isEmpty() && data == null) {
            folder = collection.equals("images") ? Environment.DIRECTORY_PICTURES : collection.equals("video") ? Environment.DIRECTORY_MOVIES
                    : collection.equals("audio") ? Environment.DIRECTORY_MUSIC : Environment.DIRECTORY_DOWNLOADS;
        }
        if (type == null) {
            type = name != null ? type(name) : collection.equals("images") ? "image/jpeg" : collection.equals("video") ? "video/mp4"
                    : collection.equals("audio") ? "audio/mpeg" : "application/octet-stream";
        }
        if (name == null || name.isEmpty()) {
            name = String.valueOf(System.currentTimeMillis());
        }
        // No folder of a name and no way out of the storage.
        name = name.replace('/', '_').replace('\\', '_');
        StringBuilder clean = new StringBuilder();
        for (String part : folder.replace('\\', '/').split("/")) {
            if (part.equals("..")) {
                throw new IllegalArgumentException("Invalid relative path");
            }
            if (!part.isEmpty() && !part.equals(".")) {
                clean.append(part).append('/');
            }
        }
        File directory = new File(STORAGE, clean.toString());
        directory.mkdirs();
        // The name's extension follows the type, and a taken name gets a number, as MediaProvider does.
        String extension = MimeTypeMap.getSingleton().getExtensionFromMimeType(type);
        if (extension != null && !type.equals(type(name)) && !type.equals("application/octet-stream")) {
            name = name + "." + extension;
        }
        int dot = name.lastIndexOf('.');
        String stem = dot > 0 ? name.substring(0, dot) : name;
        String end = dot > 0 ? name.substring(dot) : "";
        File file = new File(directory, name);
        try {
            for (int i = 1; !file.createNewFile(); i++) {
                if (i > 1000) {
                    return null;
                }
                file = new File(directory, stem + " (" + i + ")" + end);
            }
        } catch (IOException e) {
            throw new IllegalStateException("Failed to create " + clean + name, e);
        }
        String path = STORAGE + "/" + clean + file.getName();
        ContentValues row = columns(path, file, type);
        row.put("date_added", System.currentTimeMillis() / 1000);
        Integer pending = values.getAsInteger(MediaColumns.IS_PENDING);
        row.put("is_pending", pending == null ? 0 : pending);
        HostPublicFiles.pending(path, pending != null && pending != 0);
        row.put("owner_package_name", HostActivityLauncher.applicationInfo().packageName);
        index().delete("files", "_data=?", new String[] {path});
        long id = index().insert("files", null, row);
        return id < 0 ? null : ContentUris.withAppendedId(uri, id);
    }

    /** The files a change is about: the URI's own entry, or those of the selection. */
    private List<String[]> chosen(Uri uri, String selection, String[] selectionArgs) {
        List<String[]> result = new ArrayList<>();
        String collection = collection(uri);
        if (!HostActivityLauncher.interactive() || collection == null || internal(uri)) {
            return result;
        }
        update();
        SQLiteQueryBuilder builder = new SQLiteQueryBuilder();
        builder.setTables("files");
        builder.appendWhere(where(collection) + (id(uri) != null ? " AND _id=" + id(uri) : ""));
        try (Cursor c = builder.query(index(), new String[] {"_id", "_data", "mime_type"}, selection, selectionArgs, null, null, null)) {
            while (c.moveToNext()) {
                result.add(new String[] {c.getString(0), c.getString(1), c.getString(2)});
            }
        }
        return result;
    }

    @Override
    public synchronized int delete(Uri uri, String selection, String[] selectionArgs) {
        int count = 0;
        for (String[] row : chosen(uri, selection, selectionArgs)) {
            new File(row[1]).delete();
            HostPublicFiles.pending(row[1], false);
            count += index().delete("files", "_id=?", new String[] {row[0]});
        }
        return count;
    }

    @Override
    public synchronized int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        int count = 0;
        for (String[] row : chosen(uri, selection, selectionArgs)) {
            File file = new File(row[1]);
            String path = row[1];
            String name = values.getAsString(MediaColumns.DISPLAY_NAME);
            if (name != null && !name.isEmpty() && !name.equals(file.getName()) && name.indexOf('/') < 0 && name.indexOf('\\') < 0) {
                File renamed = new File(file.getParentFile(), name);
                if (!renamed.exists() && file.renameTo(renamed)) {
                    path = path.substring(0, path.lastIndexOf('/') + 1) + name;
                    file = renamed;
                }
            }
            ContentValues changed = columns(path, file, row[2]);
            Integer pending = values.getAsInteger(MediaColumns.IS_PENDING);
            if (pending != null) {
                changed.put("is_pending", pending);
                HostPublicFiles.pending(path, pending != 0);
            }
            count += index().update("files", changed, "_id=?", new String[] {row[0]});
        }
        return count;
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        String path;
        synchronized (this) {
            path = HostActivityLauncher.interactive() ? entry(uri, "_data") : null;
        }
        if (path == null) {
            throw new FileNotFoundException("No media entry for " + uri);
        }
        if (internal(uri) && !"r".equals(mode)) {
            throw new FileNotFoundException("The device's own sounds are read-only");
        }
        return ParcelFileDescriptor.open(new File(path), ParcelFileDescriptor.parseMode(mode));
    }

    @Override
    public synchronized Bundle call(String method, String arg, Bundle extras) {
        HostLog.record("media.call " + method);
        Bundle result = new Bundle();
        if ("scan_file".equals(method) && arg != null && HostActivityLauncher.interactive()) {
            update();
            try (Cursor c = index().rawQuery("SELECT _id FROM files WHERE _data=?", new String[] {arg})) {
                if (c.moveToFirst()) {
                    result.putParcelable(android.content.Intent.EXTRA_STREAM,
                            MediaStore.Files.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY, c.getLong(0)));
                }
            }
        } else if ("get_version".equals(method)) {
            result.putString(android.content.Intent.EXTRA_TEXT, "1");
        } else if ("get_generation".equals(method)) {
            result.putLong(android.content.Intent.EXTRA_INDEX, 1);
        }
        return result;
    }
}
