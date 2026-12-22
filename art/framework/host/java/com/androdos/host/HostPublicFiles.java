// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Iterator;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * What the app saves for its user (art/framework/ACTIVITY-HOST.md, "Files an
 * app saves"). On a phone the user finds a saved file in Download, Pictures
 * and so on; here those folders are inside the app's own storage. So a copy of
 * every file the app finishes there goes to {@code Downloads\AndroDos\<app>}
 * of the Windows user. The engine makes that file (desktop_request.cpp,
 * {@code keep}); the app cannot choose the place. The app's own file stays.
 *
 * A thread looks at the folders every few seconds, so it makes no difference
 * how the app saves (MediaStore, a path, a native library). Files that were
 * there before, that the user copied in, that MediaStore holds as pending or
 * that still grow are left alone. What an earlier run did not get to is in
 * {@code /data/unsaved-files.txt}.
 */
final class HostPublicFiles {
    private static final String STORAGE = "/storage/emulated/0";
    private static final String[] FOLDERS = {"Download", "Documents", "Pictures", "DCIM", "Movies", "Music", "Recordings", "Podcasts", "Audiobooks"};
    /** Names downloads have until they are whole. */
    private static final String[] PARTS = {".part", ".partial", ".tmp", ".temp", ".download", ".crdownload"};
    private static final File WAITING = new File("/data/unsaved-files.txt");
    private static final int MOST_FILES = 20000;
    private static final int MOST_COPIES = 500;  // in one run
    private static final long PAUSE = 3000;

    /** Files MediaStore holds as unfinished. */
    private static final Set<String> PENDING = new HashSet<>();

    private HostPublicFiles() {}

    static void pending(String path, boolean pending) {
        synchronized (PENDING) {
            if (pending) {
                PENDING.add(path);
            } else {
                PENDING.remove(path);
            }
        }
    }

    /** Before the app's first activity; only a run with the engine's desktop has a place to copy to. */
    static void start() {
        if (!HostDesktop.available()) {
            return;
        }
        final long began = System.currentTimeMillis();
        final Map<String, String> known = list();
        for (String path : waiting()) {
            known.remove(path);
        }
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                try {
                    watch(known, began);
                } catch (InterruptedException | RuntimeException e) {  // never the app's failure
                    HostLog.record("files.saved " + e.getClass().getName());
                }
            }
        }, "AndroDos saved files");
        thread.setDaemon(true);
        thread.setPriority(Thread.MIN_PRIORITY);
        thread.start();
    }

    private static void watch(Map<String, String> known, long began) throws InterruptedException {
        Set<String> earlier = waiting();
        Map<String, String> seen = new HashMap<>();  // new or changed, with their state at the last look
        int copies = 0;
        long pause = PAUSE;
        while (copies < MOST_COPIES) {
            Thread.sleep(pause);
            long start = System.nanoTime();
            Map<String, String> now = list();
            pause = Math.max(PAUSE, (System.nanoTime() - start) / 1000000 * 50);  // at most a fiftieth of one core
            known.keySet().retainAll(now.keySet());
            boolean changed = seen.keySet().retainAll(now.keySet());
            for (Map.Entry<String, String> file : now.entrySet()) {
                String path = file.getKey();
                if (file.getValue().equals(known.get(path)) || file.getValue().equals(seen.get(path))) {
                    continue;
                }
                if (!known.containsKey(path) && !seen.containsKey(path) && !earlier.contains(path) && modified(file.getValue()) < began - 2000) {
                    known.put(path, file.getValue());  // an old file that came in now: copied in by the user
                    continue;
                }
                changed |= seen.put(path, file.getValue()) == null;
                now.put(path, "");  // not at rest yet
            }
            if (changed) {
                remember(seen.keySet());
            }
            for (Iterator<Map.Entry<String, String>> each = seen.entrySet().iterator(); each.hasNext() && copies < MOST_COPIES;) {
                Map.Entry<String, String> file = each.next();
                String path = file.getKey();
                if (now.get(path).isEmpty() || !finished(path)) {
                    continue;
                }
                copies++;
                copy(path);
                known.put(path, file.getValue());
                each.remove();
                remember(seen.keySet());
            }
        }
        HostLog.record("files.saved limit");
    }

    private static boolean finished(String path) {
        String name = path.toLowerCase(Locale.ROOT);
        for (String part : PARTS) {
            if (name.endsWith(part)) {
                return false;
            }
        }
        synchronized (PENDING) {
            if (PENDING.contains(path)) {
                return false;
            }
        }
        return new File(path).length() > 0;
    }

    private static void copy(String path) {
        String id = null;
        try (InputStream in = new FileInputStream(path)) {
            String inside = path.substring(STORAGE.length() + 1);
            id = HostDesktop.keep(inside);
            if (id == null) {
                return;
            }
            try (OutputStream out = HostDesktop.output(id, "rw")) {
                in.transferTo(out);
            }
            String folder = HostDesktop.kept(id, true);
            id = null;
            HostToast.show(HostDesktop.text("kept") + "\n\u200e" + folder);
        } catch (IOException | RuntimeException e) {
            HostLog.record("files.saved " + e.getClass().getName());
            HostToast.show(HostDesktop.text("not-kept"));
        } finally {
            if (id != null) {
                try {
                    HostDesktop.kept(id, false);
                } catch (IOException e) {
                    HostLog.record("files.saved unfinished");
                }
            }
        }
    }

    // ---- The folders: path -> "size time".

    private static long modified(String state) {
        return Long.parseLong(state.substring(state.indexOf(' ') + 1));
    }

    private static Map<String, String> list() {
        Map<String, String> found = new HashMap<>();
        for (String folder : FOLDERS) {
            list(new File(STORAGE, folder), STORAGE + "/" + folder, found, 0);
        }
        return found;
    }

    private static void list(File folder, String path, Map<String, String> found, int depth) {
        File[] children = depth > 8 ? null : folder.listFiles();
        if (children == null || new File(folder, ".nomedia").exists()) {
            return;  // .nomedia: the app's own data, not the user's files
        }
        for (File child : children) {
            String name = child.getName();
            if (name.startsWith(".") || name.indexOf('\n') >= 0 || found.size() >= MOST_FILES) {
                continue;
            }
            if (child.isDirectory()) {
                list(child, path + "/" + name, found, depth + 1);
            } else {
                found.put(path + "/" + name, child.length() + " " + child.lastModified());
            }
        }
    }

    private static Set<String> waiting() {
        Set<String> result = new HashSet<>();
        try (InputStream in = new FileInputStream(WAITING)) {
            for (String line : new String(in.readAllBytes(), StandardCharsets.UTF_8).split("\n")) {
                if (line.startsWith(STORAGE + "/")) {
                    result.add(line);
                }
            }
        } catch (IOException e) {
            // Nothing was left.
        }
        return result;
    }

    private static void remember(Set<String> paths) {
        if (paths.isEmpty()) {
            WAITING.delete();
            return;
        }
        try (OutputStream out = new FileOutputStream(WAITING)) {
            out.write((String.join("\n", paths) + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            HostLog.record("files.saved list");
        }
    }
}
