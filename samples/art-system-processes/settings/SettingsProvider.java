// SPDX-License-Identifier: Apache-2.0
package com.androdos.settingsfixture;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.SharedMemory;

import java.io.File;
import java.io.FileDescriptor;
import java.io.FileInputStream;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;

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
        if (method.equals("take")) {
            try {
                return take(extras);
            } catch (Exception e) {
                Bundle failed = new Bundle();
                failed.putString("file", e.toString());
                return failed;
            }
        }
        Bundle result = new Bundle();
        if (method.equals("open") || method.equals("change")) {
            // An address of the caller's, opened as this package.
            long identity = Binder.clearCallingIdentity();
            try (ParcelFileDescriptor file = getContext().getContentResolver().openFileDescriptor(Uri.parse(argument), method.equals("open") ? "r" : "rw")) {
                result.putString("value", text(file.getFileDescriptor()));
            } catch (Exception e) {
                result.putString("value", e.getClass().getSimpleName());
            } finally {
                Binder.restoreCallingIdentity(identity);
            }
            return result;
        }
        if (method.equals("module")) {
            try {
                result.putString("value", unpack());
            } catch (IOException e) {
                result.putString("value", e.toString());
            }
            return result;
        }
        if (method.equals("pipe_end")) {
            result.putString("value", pipe);
            return result;
        }
        result.putString("value", method + ":" + argument + ":" + getCallingPackage());
        return result;
    }

    /** A file with code, put together beside its place and then renamed into it; and one of the package's own beside the folder. */
    private String unpack() throws IOException {
        File folder = getContext().getDir("chimera", 0), module = new File(folder, "m/00000001/module.apk");
        try (FileOutputStream out = new FileOutputStream(new File(getContext().getFilesDir(), "own.txt"))) {
            out.write(1);
        }
        if (!module.exists()) {
            File part = new File(folder, "part.apk");
            java.nio.file.Files.copy(new File(getContext().getPackageCodePath()).toPath(), part.toPath());
            if (!module.getParentFile().mkdirs() || !part.setReadOnly() || !part.renameTo(module)) {
                throw new IOException("The module was not put in its place");
            }
        }
        return module.getPath();
    }

    /** "file": one of this process's own; "pipe": written while the caller reads. */
    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        File file = new File(getContext().getFilesDir(), "given.txt");
        if ("pipe".equals(uri.getLastPathSegment())) {
            return openPipeHelper(uri, "text/plain", null, null, new PipeDataWriter<Object>() {
                @Override
                public void writeDataToPipe(ParcelFileDescriptor output, Uri uri, String type, Bundle options, Object nothing) {
                    try (FileOutputStream out = new FileOutputStream(output.getFileDescriptor())) {
                        byte[] part = new byte[100000];
                        for (int i = 0; i < 12; i++) {
                            java.util.Arrays.fill(part, (byte) ('a' + i));
                            out.write(part);
                        }
                    } catch (IOException e) {
                        pipe = e.getClass().getSimpleName();
                    }
                }
            });
        }
        try {
            if (!file.exists()) {
                try (FileOutputStream out = new FileOutputStream(file)) {
                    out.write("written by the provider".getBytes(StandardCharsets.UTF_8));
                }
            }
        } catch (IOException e) {
            throw new FileNotFoundException(e.toString());
        }
        return ParcelFileDescriptor.open(file, ParcelFileDescriptor.parseMode(mode));
    }

    private static String text(FileDescriptor from) throws IOException {
        byte[] part = new byte[4096];
        int n = new FileInputStream(from).read(part);
        return n < 0 ? "" : new String(part, 0, n, StandardCharsets.UTF_8);
    }

    /** What the caller hands over: a file it has read a part of, one end of a socket pair, memory. */
    private Bundle take(Bundle given) throws Exception {
        given.setClassLoader(SettingsProvider.class.getClassLoader());
        Bundle result = new Bundle();
        try (ParcelFileDescriptor file = given.getParcelable("file", ParcelFileDescriptor.class)) {
            result.putString("file", text(file.getFileDescriptor()));
            try {
                new FileOutputStream(file.getFileDescriptor()).write(1);
                result.putString("read_only", "written");
            } catch (IOException e) {
                result.putString("read_only", "refused");
            }
        }
        try (ParcelFileDescriptor file = given.getParcelable("write", ParcelFileDescriptor.class)) {
            new FileOutputStream(file.getFileDescriptor()).write("by the provider".getBytes(StandardCharsets.UTF_8));
        }
        ParcelFileDescriptor socket = given.getParcelable("socket", ParcelFileDescriptor.class);
        String said = text(socket.getFileDescriptor());
        new FileOutputStream(socket.getFileDescriptor()).write(("answer to " + said).getBytes(StandardCharsets.UTF_8));
        socket.close();
        try (SharedMemory memory = given.getParcelable("memory", SharedMemory.class)) {
            ByteBuffer map = memory.mapReadWrite();
            result.putString("memory", memory.getSize() + " " + map.get(0) + " " + map.get(memory.getSize() - 1));
            map.put(1, (byte) 77);
            SharedMemory.unmap(map);
        }
        try (SharedMemory memory = given.getParcelable("memory_read", SharedMemory.class)) {
            ByteBuffer map = memory.mapReadOnly();
            String seen = String.valueOf(map.get(0));
            SharedMemory.unmap(map);
            try {
                SharedMemory.unmap(memory.mapReadWrite());
                seen += " written";
            } catch (Exception e) {
                seen += " refused";
            }
            result.putString("memory_read", seen);
        }
        return result;
    }

    private static volatile String pipe = "";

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
