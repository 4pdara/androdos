// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * The app's native libraries as files in its nativeLibraryDir. The package installer unpacks them once, at the
 * installation; here a start does, but only when something changed: an app of 100 MB of libraries does not write them
 * again each time it opens. What was unpacked is kept in /data/system (name, size and CRC-32 from the APK, and the
 * time of the file), and a file whose size or time is another one now makes all of them anew. Files that the
 * installed version does not have go away, as with an update on a phone.
 */
final class HostNativeLibraries {
    private static final String HEADER = "androdos-libraries 1\n";

    private HostNativeLibraries() {}

    /** Takes away what {@link #place} put into {@code directory}. */
    static void remove(String owner, File directory) {
        if (!new File("/data/system/androdos-libraries-" + owner).delete()) {
            return;
        }
        File[] there = directory.listFiles();
        for (File file : there != null ? there : new File[0]) {
            if (file.getName().endsWith(".so") && file.isFile()) {
                file.delete();
            }
        }
        directory.delete();
    }

    /** Puts {@code entries} (each from the APK at the same place in {@code from}) into {@code directory}. True: they were there. */
    static boolean place(String owner, String prefix, List<ZipFile> from, List<ZipEntry> entries, File directory) throws IOException {
        File record = new File("/data/system/androdos-libraries-" + owner);
        String now = describe(prefix, entries, directory);
        if (now != null && now.equals(read(record))) {
            return true;
        }
        record.delete();
        Set<String> wanted = new HashSet<>();
        for (int i = 0; i < entries.size(); i++) {
            ZipEntry entry = entries.get(i);
            String name = entry.getName().substring(prefix.length());
            wanted.add(name);
            try (InputStream in = from.get(i).getInputStream(entry);
                 FileOutputStream out = new FileOutputStream(new File(directory, name))) {
                byte[] buffer = new byte[65536];
                for (int n; (n = in.read(buffer)) > 0; ) {
                    out.write(buffer, 0, n);
                }
            }
        }
        File[] there = directory.listFiles();
        for (File file : there != null ? there : new File[0]) {
            if (file.getName().endsWith(".so") && !wanted.contains(file.getName()) && file.isFile()) {
                file.delete();
            }
        }
        now = describe(prefix, entries, directory);
        if (now != null) {
            write(record, now);
        }
        return false;
    }

    /** What the record says of these libraries when the files are whole; null when one is missing or has another size. */
    private static String describe(String prefix, List<ZipEntry> entries, File directory) {
        StringBuilder text = new StringBuilder(HEADER);
        for (ZipEntry entry : entries) {
            String name = entry.getName().substring(prefix.length());
            File file = new File(directory, name);
            if (entry.getSize() < 0 || entry.getCrc() < 0 || !file.isFile() || file.length() != entry.getSize()) {
                return null;
            }
            text.append(entry.getSize()).append(' ').append(entry.getCrc()).append(' ').append(file.lastModified()).append(' ').append(name).append('\n');
        }
        return text.toString();
    }

    private static String read(File record) {
        if (!record.isFile() || record.length() > 1 << 20) {
            return null;
        }
        try (InputStream in = new FileInputStream(record)) {
            return new String(in.readAllBytes(), StandardCharsets.UTF_8);
        } catch (IOException e) {
            return null;
        }
    }

    /** Without a record the next start unpacks them again: nothing else depends on it. */
    private static void write(File record, String text) {
        File fresh = new File(record.getPath() + ".new");
        try {
            android.system.Os.mkdir(record.getParent(), 0700);
        } catch (android.system.ErrnoException e) {
            // there already, or the file below says what is wrong
        }
        try (FileOutputStream out = new FileOutputStream(fresh)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            HostLog.record("installer.nativeLibraries.record " + e);
            fresh.delete();
            return;
        }
        if (!fresh.renameTo(record)) {
            fresh.delete();
        }
    }
}
