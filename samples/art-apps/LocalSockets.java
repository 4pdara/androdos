// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.content.Context;
import android.net.Credentials;
import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.system.Os;

import java.io.File;
import java.io.FileDescriptor;
import java.io.IOException;
import java.io.InputStream;
import java.util.Arrays;

/**
 * LocalSocket and LocalServerSocket between two parts of one app, as terminals, debug bridges and
 * libraries with a helper thread use them.
 */
final class LocalSockets {
    private LocalSockets() {}

    static String run(Context context) throws Exception {
        String abstractName = "androdos-apps-" + Process.myPid();
        File file = new File(context.getFilesDir(), "apps.sock");
        // A name nobody listens on.
        try (LocalSocket nobody = new LocalSocket()) {
            nobody.connect(new LocalSocketAddress(abstractName));
            return "connected to nobody";
        } catch (IOException expected) {
            // refused
        }
        String abstractly = talk(new LocalServerSocket(abstractName), new LocalSocketAddress(abstractName), context);
        if (abstractly != null) {
            return "abstract: " + abstractly;
        }
        // A name in the app's files, bound twice: Android removes the one left from before.
        for (int i = 0; i < 2; i++) {
            LocalSocketAddress address = new LocalSocketAddress(file.getPath(), LocalSocketAddress.Namespace.FILESYSTEM);
            LocalSocket bound = new LocalSocket();
            bound.bind(address);
            String filed = file.exists() ? talk(new LocalServerSocket(bound.getFileDescriptor()), address, context) : "no socket file";
            bound.close();
            if (filed != null) {
                return "file " + i + ": " + filed;
            }
        }
        if (!file.delete()) {
            return "the socket file stayed";
        }
        // Nothing of Android's own is reachable.
        try (LocalSocket system = new LocalSocket()) {
            system.connect(new LocalSocketAddress("zygote", LocalSocketAddress.Namespace.RESERVED));
            return "connected to zygote";
        } catch (IOException expected) {
            return closedWhileAccepting(abstractName);
        }
    }

    private static String talk(final LocalServerSocket server, LocalSocketAddress address, Context context) throws Exception {
        final String[] served = {"did not end"};
        final File note = new File(context.getFilesDir(), "carried.txt");
        try (java.io.OutputStream out = new java.io.FileOutputStream(note)) {
            out.write("carried".getBytes("UTF-8"));
        }
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                try (LocalSocket peer = server.accept()) {
                    byte[] data = readFully(peer.getInputStream(), 100000);
                    int sum = 0;
                    for (byte b : data) sum += b & 0xff;
                    // The answer carries an open file and an end of a pipe.
                    FileDescriptor file = Os.open(note.getPath(), android.system.OsConstants.O_RDONLY, 0);
                    FileDescriptor[] pipe = Os.pipe();
                    peer.setFileDescriptorsForSend(new FileDescriptor[] {file, pipe[1]});
                    peer.getOutputStream().write(sum & 0xff);
                    peer.setFileDescriptorsForSend(null);
                    Os.close(file);
                    Os.close(pipe[1]);
                    byte[] through = new byte[8];
                    int n = Os.read(pipe[0], through, 0, 8);
                    int end = Os.read(pipe[0], through, n, 1);
                    Os.close(pipe[0]);
                    served[0] = n == 3 && end == 0 && peer.getInputStream().read() == -1 ? null : "pipe " + n + " " + end;
                } catch (Exception e) {
                    served[0] = e.toString();
                }
            }
        });
        thread.start();
        byte[] sent = new byte[100000];
        int sum = 0;
        for (int i = 0; i < sent.length; i++) {
            sent[i] = (byte) (i * 7);
            sum += sent[i] & 0xff;
        }
        try (LocalSocket client = new LocalSocket()) {
            client.connect(address);
            if (!client.isConnected()) {
                return "not connected";
            }
            Credentials who = client.getPeerCredentials();
            if (who.getPid() != Process.myPid() || who.getUid() != Process.myUid()) {
                return "peer " + who.getPid() + " " + who.getUid() + ", this is " + Process.myPid() + " " + Process.myUid();
            }
            client.setSoTimeout(200);
            long before = System.nanoTime();
            try {
                return "read " + client.getInputStream().read() + " before anything was sent";
            } catch (IOException expected) {
                if (System.nanoTime() - before < 150000000L) {
                    return "the timeout did not wait: " + expected;
                }
            }
            if (client.getSoTimeout() != 200) {
                return "timeout " + client.getSoTimeout();
            }
            client.setSoTimeout(20000);
            client.getOutputStream().write(sent);
            int answer = client.getInputStream().read();
            FileDescriptor[] carried = client.getAncillaryFileDescriptors();
            if (answer != (sum & 0xff) || carried == null || carried.length != 2) {
                return "answer " + answer + " of " + (sum & 0xff) + ", descriptors " + (carried == null ? -1 : carried.length);
            }
            byte[] text = new byte[16];
            int n = Os.read(carried[0], text, 0, 16);
            Os.write(carried[1], new byte[] {1, 2, 3}, 0, 3);
            Os.close(carried[0]);
            Os.close(carried[1]);
            client.shutdownOutput();
            thread.join(20000);
            if (n != 7 || !"carried".equals(new String(text, 0, n, "UTF-8"))) {
                return "the carried file: " + n;
            }
            if (client.getInputStream().read() != -1) {
                return "more after the end";
            }
        } finally {
            server.close();
        }
        return served[0] == null && note.delete() ? null : "served: " + served[0];
    }

    /** close() on another thread ends a waiting accept(); a socket pair carries whole messages. */
    private static String closedWhileAccepting(String name) throws Exception {
        final LocalServerSocket server = new LocalServerSocket(name);
        final String[] ended = {"accept did not end"};
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                try {
                    server.accept();
                    ended[0] = "accepted";
                } catch (IOException expected) {
                    ended[0] = null;
                }
            }
        });
        thread.start();
        Thread.sleep(100);
        server.close();
        thread.join(10000);
        if (ended[0] != null) {
            return ended[0];
        }
        ParcelFileDescriptor[] pair = ParcelFileDescriptor.createReliableSocketPair();
        pair[0].closeWithError("as told");
        try (InputStream in = new ParcelFileDescriptor.AutoCloseInputStream(pair[1])) {
            return "read " + in.read() + " from a pair closed with an error";
        } catch (IOException expected) {
            return String.valueOf(expected.getMessage()).contains("as told") ? null : "pair: " + expected;
        }
    }

    private static byte[] readFully(InputStream in, int count) throws IOException {
        byte[] data = new byte[count];
        for (int done = 0; done < count;) {
            int n = in.read(data, done, count - done);
            if (n < 0) {
                return Arrays.copyOf(data, done);
            }
            done += n;
        }
        return data;
    }
}
