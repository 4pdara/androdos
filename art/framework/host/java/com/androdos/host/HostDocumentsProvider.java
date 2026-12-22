// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.provider.DocumentsContract.Root;

import com.android.internal.content.FileSystemProvider;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;

/**
 * The app's shared storage ({@code /storage/emulated/0}, a directory inside
 * its own AppContainer data) as Android's ExternalStorageProvider presents
 * it: authority {@code com.android.externalstorage.documents}, root
 * {@code primary}, document IDs {@code primary:<relative path>}. Everything
 * else (create, open, rename, delete, query, child listings, notifications)
 * is the original framework {@link FileSystemProvider}. A document ID never
 * resolves outside the root: canonical paths are checked, unlike the device
 * provider, whose root is a mount point of its own.
 *
 * <p>Files the user chose in Windows' Open dialog ({@link HostWindowsFiles})
 * are read-only copies under {@code /data/picked}; they are documents
 * {@code windows:<n>/<name>} of the same provider (not a browsable root).
 */
public final class HostDocumentsProvider extends FileSystemProvider {
    static final String AUTHORITY = "com.android.externalstorage.documents";
    static final String ROOT_ID = "primary";
    /** Document IDs of files picked in Windows' Open dialog. */
    static final String WINDOWS_ID = "windows";
    /** Document IDs of files the user chose to save to in Windows' Save dialog ({@link HostDesktop}). */
    static final String SAVED_ID = "saved";
    private static final String[] ROOT_PROJECTION = {
            Root.COLUMN_ROOT_ID, Root.COLUMN_FLAGS, Root.COLUMN_ICON, Root.COLUMN_TITLE,
            Root.COLUMN_DOCUMENT_ID, Root.COLUMN_AVAILABLE_BYTES,
    };
    private static final String[] DOCUMENT_PROJECTION = {
            Document.COLUMN_DOCUMENT_ID, Document.COLUMN_MIME_TYPE, Document.COLUMN_DISPLAY_NAME,
            Document.COLUMN_LAST_MODIFIED, Document.COLUMN_FLAGS, Document.COLUMN_SIZE,
    };

    private final File root;

    public HostDocumentsProvider() {
        this(new File("/storage/emulated/0"));
    }

    HostDocumentsProvider(File root) {
        this.root = root;
    }

    @Override
    public boolean onCreate() {
        super.onCreate(DOCUMENT_PROJECTION);
        return true;
    }

    @Override
    public Cursor queryRoots(String[] projection) {
        MatrixCursor result = new MatrixCursor(projection != null ? projection : ROOT_PROJECTION);
        MatrixCursor.RowBuilder row = result.newRow();
        row.add(Root.COLUMN_ROOT_ID, ROOT_ID);
        row.add(Root.COLUMN_FLAGS, Root.FLAG_LOCAL_ONLY | Root.FLAG_SUPPORTS_CREATE | Root.FLAG_SUPPORTS_IS_CHILD);
        row.add(Root.COLUMN_TITLE, HostDocumentPicker.text("storage"));
        row.add(Root.COLUMN_DOCUMENT_ID, ROOT_ID + ":");
        row.add(Root.COLUMN_AVAILABLE_BYTES, root.getUsableSpace());
        return result;
    }

    File root() {
        if (!root.exists()) {
            root.mkdirs();
        }
        return root;
    }

    private String canonicalRoot() throws FileNotFoundException {
        try {
            return root().getCanonicalPath();
        } catch (IOException e) {
            throw new FileNotFoundException("Failed to canonicalize the storage root");
        }
    }

    private static boolean under(String path, String base) {
        return path.equals(base) || path.startsWith(base + "/") || path.startsWith(base + File.separator);
    }

    @Override
    protected File getFileForDocId(String docId, boolean visible) throws FileNotFoundException {
        // No separate "visible" path (sdcardfs) and no media index: like a
        // device root without a visible path, so the framework opens files
        // directly and skips media-store transcoding.
        if (visible) {
            return null;
        }
        int split = docId == null ? -1 : docId.indexOf(':', 1);
        String prefix = split < 0 ? null : docId.substring(0, split);
        boolean windows = WINDOWS_ID.equals(prefix);
        if (!ROOT_ID.equals(prefix) && !windows) {
            throw new FileNotFoundException("No root for " + docId);
        }
        File base = windows ? HostWindowsFiles.PICKED : root();
        File target;
        String canonicalBase;
        try {
            target = new File(base, docId.substring(split + 1)).getCanonicalFile();
            canonicalBase = windows ? base.getCanonicalPath() : canonicalRoot();
        } catch (IOException e) {
            throw new FileNotFoundException("Failed to canonicalize " + docId);
        }
        if (!under(target.getPath(), canonicalBase) || (windows && target.getPath().equals(canonicalBase))) {
            throw new FileNotFoundException("Outside shared storage: " + docId);
        }
        if (!target.exists()) {
            throw new FileNotFoundException("Missing file for " + docId);
        }
        return target;
    }

    @Override
    protected String getDocIdForFile(File file) throws FileNotFoundException {
        String path = file.getAbsolutePath();
        for (String base : new String[] {picked(), HostWindowsFiles.PICKED.getAbsolutePath()}) {
            if (base != null && under(path, base) && !path.equals(base)) {
                return WINDOWS_ID + ":" + path.substring(base.length() + 1).replace(File.separatorChar, '/');
            }
        }
        for (String base : new String[] {canonicalRoot(), root().getAbsolutePath()}) {
            if (path.equals(base)) {
                return ROOT_ID + ":";
            }
            if (under(path, base)) {
                return ROOT_ID + ":" + path.substring(base.length() + 1).replace(File.separatorChar, '/');
            }
        }
        throw new FileNotFoundException("Failed to find root that contains " + path);
    }

    private static String picked() {
        try {
            return HostWindowsFiles.PICKED.getCanonicalPath();
        } catch (IOException e) {
            return null;
        }
    }

    /** The document URI of a file picked in Windows' Open dialog. */
    Uri windowsDocument(File file) throws FileNotFoundException {
        String docId = getDocIdForFile(file);
        if (!docId.startsWith(WINDOWS_ID + ":")) {
            throw new FileNotFoundException("Not a picked file: " + file);
        }
        return DocumentsContract.buildDocumentUri(AUTHORITY, docId);
    }

    /** The path of a shared-storage file relative to the root ("" for the root). */
    String getDocIdForFileForPicker(File file) throws FileNotFoundException {
        return getDocIdForFile(file).substring(ROOT_ID.length() + 1);
    }

    // ---- Files of the Windows user the app may write (HostDesktop): no
    // place in the guest's file system, only what the engine opens.

    private static String saved(String docId) {
        return docId != null && docId.startsWith(SAVED_ID + ":") ? docId.substring(SAVED_ID.length() + 1) : null;
    }

    /** The document URI of a file chosen in Windows' Save dialog. */
    static Uri savedDocument(String id) {
        return DocumentsContract.buildDocumentUri(AUTHORITY, SAVED_ID + ":" + id);
    }

    private static String type(String name) {
        int dot = name.lastIndexOf('.');
        String type = dot < 0 ? null : android.webkit.MimeTypeMap.getSingleton()
                .getMimeTypeFromExtension(name.substring(dot + 1).toLowerCase(java.util.Locale.ROOT));
        return type != null ? type : "application/octet-stream";
    }

    @Override
    public Cursor queryDocument(String docId, String[] projection) throws FileNotFoundException {
        String id = saved(docId);
        if (id == null) {
            return super.queryDocument(docId, projection);
        }
        String name = id.substring(id.indexOf('/') + 1);
        MatrixCursor result = new MatrixCursor(projection != null ? projection : DOCUMENT_PROJECTION);
        MatrixCursor.RowBuilder row = result.newRow();
        try (android.os.ParcelFileDescriptor file = openDocument(docId, "r", null)) {
            android.system.StructStat stat = android.system.Os.fstat(file.getFileDescriptor());
            row.add(Document.COLUMN_DOCUMENT_ID, docId);
            row.add(Document.COLUMN_DISPLAY_NAME, name);
            row.add(Document.COLUMN_MIME_TYPE, type(name));
            row.add(Document.COLUMN_SIZE, stat.st_size);
            row.add(Document.COLUMN_LAST_MODIFIED, stat.st_mtime * 1000L);
            row.add(Document.COLUMN_FLAGS, Document.FLAG_SUPPORTS_WRITE);
        } catch (IOException | android.system.ErrnoException e) {
            throw new FileNotFoundException("Missing file for " + docId);
        }
        return result;
    }

    @Override
    public String getDocumentType(String docId) throws FileNotFoundException {
        String id = saved(docId);
        return id == null ? super.getDocumentType(docId) : type(id);
    }

    @Override
    public android.os.ParcelFileDescriptor openDocument(String docId, String mode, android.os.CancellationSignal signal)
            throws FileNotFoundException {
        String id = saved(docId);
        return id == null ? super.openDocument(docId, mode, signal)
                : new android.os.ParcelFileDescriptor(HostDesktop.open(id, mode));
    }

    @Override
    public boolean isChildDocument(String parentDocId, String docId) {
        return saved(docId) == null && saved(parentDocId) == null && super.isChildDocument(parentDocId, docId);
    }

    @Override
    protected Uri buildNotificationUri(String docId) {
        return DocumentsContract.buildChildDocumentsUri(AUTHORITY, docId);
    }
}
