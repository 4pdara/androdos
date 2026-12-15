// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.io.PrintStream;

/**
 * The app process's System.out and System.err, one write per complete line.
 *
 * libcore's own streams buffer 128 bytes, so a long line (ANDRODOS_APP_ENV,
 * the path and report lines) reached the process's standard error in several
 * writes, and another thread's native log line could land between them (run
 * 49532401665, FlorisBoard). Here every complete line goes to the descriptor
 * in one write; the engine's standard-stream write holds the C runtime's
 * stderr lock for the whole buffer, the lock native log writers hold for
 * theirs, so neither cuts the other's line.
 */
final class HostLineOutput extends OutputStream {
    /** A partial line this long is written as it is (never held without bound). */
    private static final int MAX_PENDING = 1 << 20;
    private static boolean installed;

    private final FileOutputStream out;
    private byte[] pending = new byte[512];
    private int length;

    private HostLineOutput(FileDescriptor descriptor) {
        out = new FileOutputStream(descriptor);
    }

    static synchronized void install() {
        if (installed) return;
        installed = true;
        System.out.flush();
        System.err.flush();
        System.setOut(new PrintStream(new HostLineOutput(FileDescriptor.out), true));
        System.setErr(new PrintStream(new HostLineOutput(FileDescriptor.err), true));
    }

    @Override
    public synchronized void write(int b) throws IOException {
        write(new byte[] {(byte) b}, 0, 1);
    }

    @Override
    public synchronized void write(byte[] b, int off, int len) throws IOException {
        if (off < 0 || len < 0 || off > b.length - len) throw new IndexOutOfBoundsException();
        if (len == 0) return;
        if (length + len > pending.length) {
            byte[] grown = new byte[Math.max(pending.length * 2, length + len)];
            System.arraycopy(pending, 0, grown, 0, length);
            pending = grown;
        }
        System.arraycopy(b, off, pending, length, len);
        int end = -1;
        for (int i = length + len - 1; i >= length; i--) {
            if (pending[i] == '\n') {
                end = i + 1;
                break;
            }
        }
        length += len;
        if (end < 0 && length >= MAX_PENDING) end = length;
        if (end > 0) {
            out.write(pending, 0, end);
            System.arraycopy(pending, end, pending, 0, length - end);
            length -= end;
        }
    }

    /** Complete lines are written as they end; a partial line waits for its end. */
    @Override
    public synchronized void flush() {}

    @Override
    public synchronized void close() throws IOException {
        if (length > 0) out.write(pending, 0, length);
        length = 0;
    }
}
