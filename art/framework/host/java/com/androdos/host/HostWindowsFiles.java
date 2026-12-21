// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/**
 * Windows' own Open dialog for the app (art/framework/ACTIVITY-HOST.md,
 * "Files of the Windows user"). The engine shows it outside the AppContainer,
 * as the Windows user, and copies the file the user chose into
 * {@code /data/picked/<n>/} (the engine's {@code first\picked}), which the
 * app may read but not change. The app only signals the request and waits
 * (natives in art/windows/java/framework_file_pick.cpp, registered by the
 * activity host); the answer is {@code /data/picked/result.txt}, written by
 * the engine:
 * <pre>
 * androdos-file-pick 1
 * sequence=N
 * status=picked|cancelled|failed
 * file=N/name      (picked only)
 * size=bytes       (picked only)
 * </pre>
 */
final class HostWindowsFiles {
    static final File PICKED = new File("/data/picked");
    private static int lastSequence;

    private HostWindowsFiles() {}

    /** Whether the engine offers the dialog to this run (product runs). */
    static native boolean available();

    /** Signals the engine and waits until the dialog closed: 1, or 0 (no channel) or -1 (failed). */
    private static native int pick();

    /**
     * Shows the dialog and waits for the user (never on the main thread). The
     * app's read-only copy of the chosen file, or null when the user cancelled,
     * something failed or the run has no dialog.
     */
    static synchronized File open() {
        if (!available()) {
            return null;
        }
        int answered = pick();
        if (answered != 1) {
            HostLog.record("files.pick " + answered);
            return null;
        }
        try {
            String text;
            try (FileInputStream in = new FileInputStream(new File(PICKED, "result.txt"))) {
                text = new String(in.readAllBytes(), StandardCharsets.UTF_8);
            }
            String[] lines = text.split("\n");
            if (lines.length < 3 || !"androdos-file-pick 1".equals(lines[0])) {
                HostLog.record("files.answer unknown");
                return null;
            }
            int sequence = -1;
            String status = null;
            String relative = null;
            for (String line : lines) {
                if (line.startsWith("sequence=")) {
                    sequence = Integer.parseInt(line.substring(9));
                } else if (line.startsWith("status=")) {
                    status = line.substring(7);
                } else if (line.startsWith("file=")) {
                    relative = line.substring(5);
                }
            }
            if (sequence <= lastSequence) {
                HostLog.record("files.answer stale " + sequence);
                return null;
            }
            lastSequence = sequence;
            HostLog.record("files.answer " + sequence + " " + status);
            if (!"picked".equals(status) || relative == null) {
                return null;
            }
            File base = PICKED.getCanonicalFile();
            File chosen = new File(base, relative).getCanonicalFile();
            String inside = chosen.getPath();
            if (!inside.startsWith(base.getPath() + "/") && !inside.startsWith(base.getPath() + File.separator)) {
                HostLog.record("files.answer outside");
                return null;
            }
            return chosen.isFile() ? chosen : null;
        } catch (IOException | RuntimeException e) {
            HostLog.record("files.answer " + e);
            return null;
        }
    }
}
