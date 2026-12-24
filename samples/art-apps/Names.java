// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.net.ConnectivityManager;
import android.net.DnsResolver;
import android.net.Network;
import android.os.CancellationSignal;
import android.os.Looper;
import android.os.MessageQueue;
import android.system.Os;
import android.system.OsConstants;
import android.view.Gravity;
import android.widget.TextView;

import java.io.FileDescriptor;
import java.io.InputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.MulticastSocket;
import java.net.NetworkInterface;
import java.net.PortUnreachableException;
import java.net.SocketTimeoutException;
import java.net.StandardProtocolFamily;
import java.net.StandardSocketOptions;
import java.net.URL;
import java.net.URLConnection;
import java.nio.ByteBuffer;
import java.nio.channels.DatagramChannel;
import java.nio.channels.MembershipKey;
import java.nio.channels.UnsupportedAddressTypeException;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.Executor;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;

/**
 * What an app that looks names up by android.net.DnsResolver needs (Waze and
 * OkHttp do): the main thread's MessageQueue watches descriptors
 * (art/windows/java/framework_queue.cpp), and the resolver answers
 * (art/framework/windows/connectivity/connectivity_host.cpp). Each step writes
 * a line of its own to the report: "ok", or what was wrong. After them, how
 * fast an app downloads from the addresses in the flag file. Driven by
 * scripts/apps-windows-tests.py (names_run).
 */
final class Names {
    private static final String NAME = "example.com";
    private static final int TYPE_HTTPS = 65;

    private Names() {}

    /** What the listeners of one descriptor were told, on the main thread. */
    private static final class Heard implements MessageQueue.OnFileDescriptorEventListener {
        final StringBuilder events = new StringBuilder();
        private final int[] answers;
        private int told;

        /** The events to go on listening to, after each call; the last one stays. */
        Heard(int... answers) {
            this.answers = answers;
        }

        @Override
        public synchronized int onFileDescriptorEvents(FileDescriptor fd, int events) {
            this.events.append(events);
            notifyAll();
            return answers[Math.min(told++, answers.length - 1)];
        }

        synchronized String after(int calls) throws InterruptedException {
            final long end = System.nanoTime() + TimeUnit.SECONDS.toNanos(5);
            while (told < calls && System.nanoTime() < end) {
                wait(100);
            }
            wait(200);  // one call too many would have come
            return events.toString();
        }
    }

    private static final Executor AT_ONCE = new Executor() {
        @Override
        public void execute(Runnable work) {
            work.run();
        }
    };

    /** The answer to one query. */
    private static final class Answer<T> implements DnsResolver.Callback<T> {
        private final CountDownLatch come = new CountDownLatch(1);
        volatile T value;
        volatile int rcode = -1;
        volatile String error;

        @Override
        public void onAnswer(T answer, int rcode) {
            value = answer;
            this.rcode = rcode;
            come.countDown();
        }

        @Override
        public void onError(DnsResolver.DnsException e) {
            error = e + " " + e.getCause();
            come.countDown();
        }

        boolean waited(int seconds) throws InterruptedException {
            return come.await(seconds, TimeUnit.SECONDS);
        }

        @Override
        public String toString() {
            return "rcode=" + rcode + " error=" + error;
        }
    }

    private static String same(String want, String is) {
        return want.equals(is) ? "ok" : "not " + want + " but " + is;
    }

    private static String pipes() throws Exception {
        final MessageQueue queue = Looper.getMainLooper().getQueue();
        final int input = MessageQueue.OnFileDescriptorEventListener.EVENT_INPUT;
        final int output = MessageQueue.OnFileDescriptorEventListener.EVENT_OUTPUT;
        FileDescriptor mine = new FileDescriptor();
        FileDescriptor other = new FileDescriptor();
        Os.socketpair(OsConstants.AF_UNIX, OsConstants.SOCK_STREAM, 0, mine, other);
        // Nothing to read yet; then twice while the byte stays, as it was asked to go on; then no more.
        Heard reads = new Heard(input, 0);
        queue.addOnFileDescriptorEventListener(mine, input, reads);
        Thread.sleep(300);
        String before = reads.after(0);
        Os.write(other, new byte[] {7}, 0, 1);
        String result = same("/11", before + "/" + reads.after(2));
        // A new listener of the same descriptor, for writing, which is possible at once.
        Heard writes = new Heard(0);
        queue.addOnFileDescriptorEventListener(mine, output, writes);
        result += "," + same("2", writes.after(1));
        // Taken out before anything happens: silent.
        Heard silent = new Heard(input);
        queue.addOnFileDescriptorEventListener(other, input, silent);
        queue.removeOnFileDescriptorEventListener(other);
        Os.write(mine, new byte[] {8}, 0, 1);
        result += "," + same("", silent.after(0));
        // The other side closes: an error is told also when only reading was asked for.
        byte[] left = new byte[1];
        Os.read(mine, left, 0, 1);
        Heard end = new Heard(0);
        queue.addOnFileDescriptorEventListener(mine, input, end);
        Os.close(other);
        String told = end.after(1);
        result += "," + (told.length() == 1 && told.charAt(0) > '3' ? "ok" : "at the end " + told);
        Os.close(mine);
        return result;
    }

    private static String sockets() throws Exception {
        final MessageQueue queue = Looper.getMainLooper().getQueue();
        final int input = MessageQueue.OnFileDescriptorEventListener.EVENT_INPUT;
        FileDescriptor in = Os.socket(OsConstants.AF_INET, OsConstants.SOCK_DGRAM, OsConstants.IPPROTO_UDP);
        InetAddress self = InetAddress.getByAddress(new byte[] {127, 0, 0, 1});
        Os.bind(in, new InetSocketAddress(self, 0));
        Heard packet = new Heard(0);
        queue.addOnFileDescriptorEventListener(in, input, packet);
        Thread.sleep(100);
        try (DatagramSocket out = new DatagramSocket()) {
            out.send(new DatagramPacket(new byte[] {1}, 1, self, ((InetSocketAddress) Os.getsockname(in)).getPort()));
        }
        String result = same("1", packet.after(1));
        Os.close(in);
        return result;
    }

    /** A java.net socket for packets: one that is cut to the buffer, one to a closed port (told to a connected socket only: before, while and after it is connected), and none in time. */
    private static String packets() throws Exception {
        InetAddress self = InetAddress.getByAddress(new byte[] {127, 0, 0, 1});
        String result;
        int closed;
        try (DatagramSocket in = new DatagramSocket(0, self); DatagramSocket out = new DatagramSocket()) {
            in.setSoTimeout(5000);
            out.send(new DatagramPacket(new byte[] {1, 2, 3, 4}, 4, self, in.getLocalPort()));
            DatagramPacket some = new DatagramPacket(new byte[2], 2);
            in.receive(some);
            result = same("2/2", some.getLength() + "/" + some.getData()[1]);
            closed = in.getLocalPort();
        }
        try (DatagramSocket out = new DatagramSocket()) {
            out.setSoTimeout(1500);
            out.send(new DatagramPacket(new byte[] {1}, 1, self, closed));
            try {
                out.receive(new DatagramPacket(new byte[2], 2));
                result += ",a packet from nowhere";
            } catch (SocketTimeoutException e) {
                result += ",ok";
            }
            out.connect(self, closed);
            out.send(new DatagramPacket(new byte[] {1}, 1));
            try {
                out.receive(new DatagramPacket(new byte[2], 2));
                result += ",a packet from a closed port";
            } catch (PortUnreachableException e) {
                result += ",ok";
            } catch (SocketTimeoutException e) {
                result += ",the closed port was not told";
            }
            out.disconnect();
            out.send(new DatagramPacket(new byte[] {1}, 1, self, closed));
            try {
                out.receive(new DatagramPacket(new byte[2], 2));
                result += ",a packet after disconnect";
            } catch (SocketTimeoutException e) {
                result += ",ok";
            }
        }
        return result;
    }

    /** What finds a television or a printer at home: a group joined by a java.net socket and by a channel, heard by both, and left. */
    private static String group() throws Exception {
        NetworkInterface network = NetworkInterface.getByName("wlan0");
        if (network == null) {
            return "no wlan0";
        }
        InetAddress group = InetAddress.getByName("239.255.77.7");
        String result;
        try (MulticastSocket socket = new MulticastSocket(0);
                DatagramChannel channel = DatagramChannel.open(StandardProtocolFamily.INET);
                DatagramChannel dual = DatagramChannel.open()) {  // an IPv6 socket, as most apps open it
            socket.setNetworkInterface(network);
            socket.setTimeToLive(1);
            socket.setLoopbackMode(false);
            socket.setSoTimeout(5000);
            result = same("wlan0/1", socket.getNetworkInterface().getName() + "/" + socket.getTimeToLive());
            InetSocketAddress place = new InetSocketAddress(group, socket.getLocalPort());
            socket.joinGroup(place, network);
            channel.setOption(StandardSocketOptions.SO_REUSEADDR, true);
            try {
                channel.bind(new InetSocketAddress(socket.getLocalPort()));
                return result + ",an IPv4 socket took Android's IPv6 address for any";
            } catch (UnsupportedAddressTypeException e) {
                // as on a device, where that address is ::
            }
            channel.bind(new InetSocketAddress("0.0.0.0", socket.getLocalPort()));
            MembershipKey key = channel.join(group, network);
            dual.setOption(StandardSocketOptions.SO_REUSEADDR, true);
            dual.bind(new InetSocketAddress(socket.getLocalPort()));
            MembershipKey second = dual.join(group, network);
            socket.send(new DatagramPacket(new byte[] {9}, 1, place));
            DatagramPacket heard = new DatagramPacket(new byte[4], 4);
            socket.receive(heard);
            result += "," + same("1/9", heard.getLength() + "/" + heard.getData()[0]);
            for (DatagramChannel each : new DatagramChannel[] {channel, dual}) {
                each.configureBlocking(false);
                ByteBuffer bytes = ByteBuffer.allocate(4);
                for (int i = 0; i < 50 && each.receive(bytes) == null; ++i) {
                    Thread.sleep(100);
                }
                result += "," + same("1/9", bytes.position() + "/" + bytes.get(0));
            }
            key.drop();
            second.drop();
            socket.leaveGroup(place, network);
            socket.setSoTimeout(1000);
            socket.send(new DatagramPacket(new byte[] {8}, 1, place));
            try {
                socket.receive(heard);
                result += ",heard after it left";
            } catch (SocketTimeoutException e) {
                result += ",ok";
            }
        }
        return result;
    }

    private static String addresses() throws Exception {
        Answer<List<InetAddress>> answer = new Answer<>();
        DnsResolver.getInstance().query(null, NAME, DnsResolver.FLAG_EMPTY, AT_ONCE, null, answer);
        if (!answer.waited(30)) {
            return "no answer";
        }
        return answer.rcode == 0 && answer.value != null && !answer.value.isEmpty() ? "ok" : answer.toString();
    }

    /** The same with the network named, a thread of the app's own for the answer and a way to take the question back, as Waze's connections ask. */
    private static String onNetwork(Activity activity) throws Exception {
        Network network = activity.getSystemService(ConnectivityManager.class).getActiveNetwork();
        if (network == null) {
            return "no active network";
        }
        Answer<List<InetAddress>> answer = new Answer<>();
        ExecutorService own = Executors.newSingleThreadExecutor();
        try {
            DnsResolver.getInstance().query(network, NAME, DnsResolver.FLAG_EMPTY, own, new CancellationSignal(), answer);
            if (!answer.waited(30)) {
                return "no answer";
            }
        } finally {
            own.shutdown();
        }
        return answer.rcode == 0 && answer.value != null && !answer.value.isEmpty() ? "ok" : answer.toString();
    }

    private static String raw(String name, int type, int want, boolean records) throws Exception {
        Answer<byte[]> answer = new Answer<>();
        DnsResolver.getInstance().rawQuery(null, name, DnsResolver.CLASS_IN, type, DnsResolver.FLAG_EMPTY, AT_ONCE, null, answer);
        if (!answer.waited(30)) {
            return "no answer";
        }
        byte[] message = answer.value;
        // A DNS message: an answer (QR) to one question, with its rcode and its count of records.
        if (answer.rcode != want || message == null || message.length < 12 || message[2] >= 0 || (message[3] & 15) != want || message[5] != 1) {
            return answer + " message=" + (message == null ? "none" : String.valueOf(message.length));
        }
        return records == (message[7] != 0) ? "ok" : "records=" + message[7];
    }

    private static String cancelled() throws Exception {
        Answer<byte[]> answer = new Answer<>();
        CancellationSignal cancel = new CancellationSignal();
        DnsResolver.getInstance().rawQuery(null, "cancelled." + NAME, DnsResolver.CLASS_IN, DnsResolver.TYPE_A,
                DnsResolver.FLAG_NO_CACHE_LOOKUP, new Executor() {
                    @Override
                    public void execute(Runnable work) {
                        new Thread(work).start();
                    }
                }, cancel, answer);
        cancel.cancel();
        // The answer may have come before; an error may not.
        answer.waited(3);
        return answer.error == null ? "ok" : answer.toString();
    }

    /** How much came over HTTPS, and in how many milliseconds: at most the given bytes and 40 seconds. */
    private static String speed(String address, int most) throws Exception {
        final long start = System.nanoTime();
        URLConnection connection = new URL(address).openConnection();
        connection.setConnectTimeout(20000);
        connection.setReadTimeout(20000);
        connection.setRequestProperty("Accept-Encoding", "identity");
        byte[] some = new byte[32768];
        long bytes = 0;
        try (InputStream in = connection.getInputStream()) {
            for (int n; bytes < most && System.nanoTime() - start < 40000000000L && (n = in.read(some)) > 0;) {
                bytes += n;
            }
        }
        return bytes + " " + (System.nanoTime() - start) / 1000000;
    }

    static void start(final Activity activity) {
        TextView view = new TextView(activity);
        view.setText(NAME);
        view.setGravity(Gravity.CENTER);
        activity.setContentView(view);
        new Thread(new Runnable() {
            @Override
            public void run() {
                for (int step = 0; step < 10; ++step) {
                    String said;
                    try {
                        said = step == 0 ? pipes() : step == 1 ? sockets() : step == 2 ? addresses()
                                : step == 3 ? raw(NAME, DnsResolver.TYPE_A, 0, true)
                                : step == 4 ? raw(NAME, TYPE_HTTPS, 0, false)
                                : step == 5 ? raw("no-such-name.invalid", DnsResolver.TYPE_A, 3, false)
                                : step == 6 ? cancelled() : step == 7 ? onNetwork(activity)
                                : step == 8 ? packets() : group();
                    } catch (Exception | LinkageError e) {
                        said = String.valueOf(e);
                    }
                    AppsActivity.record(activity, "names" + step, said);
                }
                try {
                    String[] addresses = new String(java.nio.file.Files.readAllBytes(new java.io.File(activity.getFilesDir(), "names").toPath()), "UTF-8").trim().split("\\s+");
                    for (int i = 0; i < addresses.length && !addresses[i].isEmpty(); ++i) {
                        String said;
                        try {
                            said = speed(addresses[i], 20000000);
                        } catch (Exception e) {
                            said = String.valueOf(e);
                        }
                        AppsActivity.record(activity, "speed" + i, said);
                    }
                } catch (Exception e) {
                    AppsActivity.record(activity, "speed", String.valueOf(e));
                }
                AppsActivity.record(activity, "names", "done");
            }
        }, "names").start();
    }
}
