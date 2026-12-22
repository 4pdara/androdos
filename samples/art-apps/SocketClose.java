// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import java.io.IOException;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Connections closed while another thread reads from them, as HTTP libraries cancel a download
 * (AntennaPod's pictures), while new connections open: every read ends with an exception at once
 * and never with another connection's bytes.
 */
final class SocketClose {
    private static final int ROUNDS = 150;

    private SocketClose() {}

    static String run() throws Exception {
        final AtomicReference<String> wrong = new AtomicReference<>();
        final InetAddress here = InetAddress.getByName("127.0.0.1");
        try (final ServerSocket server = new ServerSocket(0, 50, here)) {
            Thread answers = new Thread("answers") {
                @Override public void run() {
                    List<Socket> open = new ArrayList<>();
                    try {
                        for (;;) {
                            Socket next = server.accept();
                            next.getOutputStream().write(open.size() % 2 == 0 ? 'q' : 'w');  // one byte, then nothing
                            open.add(next);
                        }
                    } catch (IOException closed) {
                        if (!server.isClosed()) {
                            wrong.compareAndSet(null, "server " + closed);
                        }
                        for (Socket each : open) {
                            try {
                                each.close();
                            } catch (IOException ignored) {
                                // the client went first
                            }
                        }
                    }
                }
            };
            answers.start();
            List<Thread> readers = new ArrayList<>();
            for (int i = 0; i < ROUNDS && wrong.get() == null; i++) {
                final Socket cancelled = new Socket(here, server.getLocalPort());
                final CountDownLatch reading = new CountDownLatch(1);
                Thread reader = new Thread("reader " + i) {
                    @Override public void run() {
                        try {
                            int first = cancelled.getInputStream().read();
                            reading.countDown();
                            int second = cancelled.getInputStream().read();
                            wrong.compareAndSet(null, "read " + first + " then " + second);
                        } catch (IOException expected) {
                            if (reading.getCount() != 0) {  // before the connection was closed
                                wrong.compareAndSet(null, String.valueOf(expected));
                                reading.countDown();
                            }
                        }
                    }
                };
                reader.start();
                readers.add(reader);
                if (!reading.await(20, TimeUnit.SECONDS)) {
                    return "no byte in round " + i + " " + wrong.get();
                }
                if (i % 3 == 0) {
                    Thread.sleep(2);  // surely inside the read
                }
                cancelled.close();
                // Takes the number Windows just freed, if it did so too early.
                try (Socket other = new Socket(here, server.getLocalPort())) {
                    int own = other.getInputStream().read();
                    if (own != 'q' && own != 'w') {
                        return "the next connection read " + own;
                    }
                }
            }
            for (Thread reader : readers) {
                reader.join(20000);
                if (reader.isAlive()) {
                    return "a read outlived its connection";
                }
            }
            // The same for a thread that waits in accept().
            server.close();
            answers.join(20000);
            if (answers.isAlive()) {
                return "accept outlived its socket";
            }
        }
        return wrong.get();
    }
}
