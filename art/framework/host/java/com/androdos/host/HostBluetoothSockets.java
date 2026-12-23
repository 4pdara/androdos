// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothSocket;
import android.bluetooth.IBluetoothSocketManager;
import android.content.Intent;
import android.os.Binder;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.ParcelUuid;
import android.os.SystemClock;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructPollfd;

import java.io.FileDescriptor;
import java.io.InterruptedIOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayDeque;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;
import java.util.UUID;

/**
 * Host side of {@code IBluetoothSocketManager} (art/framework/BLUETOOTH-HOST.md):
 * RFCOMM sockets of an app, each a socket of the engine. As in Android the app
 * gets a file descriptor at once, one end of a local socket pair; when the
 * device answered, its channel and a record about the connection come first in
 * it, then what the device sends. When it did not, the other end just closes.
 * There are no server sockets and no L2CAP.
 */
final class HostBluetoothSockets extends IBluetoothSocketManager.Default {
    private static final String DESCRIPTOR = "android.bluetooth.IBluetoothSocketManager";
    private static final int MOST_SOCKETS = 8;
    /** Bytes on their way to the engine that no device took yet (kSocketWindow). */
    private static final int WINDOW = 64 * 1024;
    /** How long what an app wrote before it closed waits for a device that takes nothing. */
    private static final long CLOSE_WAIT_MS = 3000;
    /** A frame of RFCOMM with this much is what most devices agree to. */
    private static final int FRAME = 990;

    /** One socket: the thread from the app's end to the engine, and the one back. */
    private static final class Link {
        final int id;
        final long address;
        final UUID uuid;
        final int channel;  // 0: by the service
        final boolean secure;
        final FileDescriptor end;
        Thread out;

        // Guarded by this.
        final ArrayDeque<byte[]> arrived = new ArrayDeque<>();
        int room = WINDOW;
        boolean opened;
        boolean ended;

        Link(int id, long address, UUID uuid, int channel, boolean secure, FileDescriptor end) {
            this.id = id;
            this.address = address;
            this.uuid = uuid;
            this.channel = channel;
            this.secure = secure;
            this.end = end;
        }

        synchronized void end() {
            ended = true;
            notifyAll();
        }
    }

    private final Binder binder = new Binder(DESCRIPTOR);
    private final HostBluetooth bluetooth;
    private final Map<Integer, Link> links = new HashMap<>();
    private int ids;

    HostBluetoothSockets(HostBluetooth bluetooth) {
        this.bluetooth = bluetooth;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public ParcelFileDescriptor connectSocket(BluetoothDevice device, int type, ParcelUuid uuid, int port, int flag) {
        HostBluetooth.needConnect();
        long address = device == null ? 0 : HostBluetoothSource.address(device.getAddress());
        int channel = uuid == null ? port : 0;
        if (type != BluetoothSocket.TYPE_RFCOMM || address == 0 || !HostBluetooth.enabled() || uuid == null && (port < 1 || port > 30)
                || uuid != null && uuid.getUuid().equals(new UUID(0, 0))) {
            HostLog.record("bluetooth.socket refused type=" + type);
            return null;
        }
        FileDescriptor own = new FileDescriptor();
        FileDescriptor app = new FileDescriptor();
        final Link link;
        synchronized (links) {
            if (links.size() >= MOST_SOCKETS) {
                HostLog.record("bluetooth.socket too many");
                return null;
            }
            try {
                Os.socketpair(OsConstants.AF_UNIX, OsConstants.SOCK_STREAM, 0, own, app);
            } catch (ErrnoException e) {
                HostLog.record("bluetooth.socket " + e.getMessage());
                return null;
            }
            link = new Link(++ids, address, uuid == null ? new UUID(0, 0) : uuid.getUuid(), channel, flag != 0, own);
            links.put(link.id, link);
        }
        link.out = thread("AndroDos Bluetooth out " + link.id, new Runnable() {
            @Override public void run() {
                out(link);
            }
        });
        thread("AndroDos Bluetooth in " + link.id, new Runnable() {
            @Override public void run() {
                in(link);
            }
        }).start();
        link.out.start();
        return new ParcelFileDescriptor(app);
    }

    private static Thread thread(String name, Runnable body) {
        Thread thread = new Thread(body, name);
        thread.setDaemon(true);
        return thread;
    }

    /** From the app to the device, until the app closes its end or this one is shut. */
    private void out(Link link) {
        // The user may be asked here, and a secure socket pairs first.
        if (!bluetooth.allowed() || !HostBluetoothSource.openSocket(link.id, link.address, link.secure, link.channel, link.uuid)) {
            link.end();
            return;
        }
        byte[] buffer = new byte[HostBluetoothSource.MOST_VALUE];
        try {
            for (;;) {
                int count;
                try {
                    count = Os.read(link.end, buffer, 0, buffer.length);
                } catch (InterruptedIOException e) {
                    continue;
                }
                if (count <= 0 || !room(link, count) || !HostBluetoothSource.writeSocket(link.id, buffer, count)) {
                    break;
                }
            }
        } catch (ErrnoException e) {
            HostLog.record("bluetooth.socket out " + e.getMessage());
        }
        if (!HostBluetoothSource.send(HostBluetoothSource.CLOSE_SOCKET, link.id)) {
            link.end();
        }
    }

    /** Waits until the engine may get so many bytes more. */
    private static boolean room(Link link, int bytes) throws ErrnoException {
        long closed = -1;
        for (;;) {
            synchronized (link) {
                if (link.ended) {
                    return false;
                }
                if (link.room >= bytes) {
                    link.room -= bytes;
                    return true;
                }
                try {
                    link.wait(250);
                } catch (InterruptedException e) {
                    return false;
                }
            }
            // The app may be gone while the device takes nothing.
            StructPollfd poll = new StructPollfd();
            poll.fd = link.end;
            Os.poll(new StructPollfd[] {poll}, 0);
            long now = SystemClock.elapsedRealtime();
            if ((poll.revents & OsConstants.POLLHUP) == 0) {
                closed = -1;
            } else if (closed < 0) {
                closed = now;
            } else if (now - closed > CLOSE_WAIT_MS) {
                return false;
            }
        }
    }

    /** From the device to the app; the last to touch the socket, so it closes it. */
    private void in(Link link) {
        boolean gone = false;
        for (boolean first = true;; first = false) {
            byte[] data;
            synchronized (link) {
                while (link.arrived.isEmpty() && !link.ended) {
                    try {
                        link.wait();
                    } catch (InterruptedException e) {
                        link.ended = true;
                    }
                }
                data = link.arrived.poll();
            }
            if (data == null) {
                break;
            }
            for (int done = 0; !gone && done < data.length;) {
                try {
                    done += Os.write(link.end, data, done, data.length - done);
                } catch (InterruptedIOException e) {
                    // Again.
                } catch (ErrnoException e) {
                    gone = true;  // the app closed it; its other thread says so to the engine
                }
            }
            if (!gone && !first) {
                HostBluetoothSource.moreSocket(link.id, data.length);
            }
        }
        // What the app did not read yet it still can; then its stream ends.
        try {
            Os.shutdown(link.end, OsConstants.SHUT_RDWR);
        } catch (ErrnoException e) {
            HostLog.record("bluetooth.socket shut " + e.getMessage());
        }
        try {
            link.out.join();
            Os.close(link.end);
        } catch (InterruptedException | ErrnoException e) {
            HostLog.record("bluetooth.socket close " + e.getClass().getName());
        }
        synchronized (links) {
            links.remove(link.id);
        }
    }

    // ---- The engine's events (reader thread).

    void event(int kind, int id, ByteBuffer in) {
        Link link;
        synchronized (links) {
            link = links.get(id);
        }
        if (link == null) {
            return;
        }
        switch (kind) {
            case HostBluetoothSource.SOCKET_OPENED: {
                byte[] start = start(link, in.get() & 0xFF);
                boolean before = connected().contains(link.address);
                synchronized (link) {
                    link.opened = true;
                    link.arrived.add(start);
                    link.notifyAll();
                }
                bluetooth.classic(link.address);
                HostLog.record("bluetooth.socket open");
                if (!before && bluetooth.audio.of(link.address) == 0) {
                    acl(BluetoothDevice.ACTION_ACL_CONNECTED, link.address);
                }
                break;
            }
            case HostBluetoothSource.SOCKET_DATA: {
                byte[] data = new byte[in.remaining()];
                in.get(data);
                synchronized (link) {
                    link.arrived.add(data);
                    link.notifyAll();
                }
                break;
            }
            case HostBluetoothSource.SOCKET_TAKEN: {
                int bytes = in.getInt();
                synchronized (link) {
                    link.room = Math.min(WINDOW, link.room + bytes);
                    link.notifyAll();
                }
                break;
            }
            case HostBluetoothSource.SOCKET_CLOSED:
                HostLog.record("bluetooth.socket closed status=" + in.get());
                closed(link);
                break;
            default:
                break;
        }
    }

    private void closed(Link link) {
        boolean opened;
        synchronized (link) {
            opened = link.opened && !link.ended;
        }
        link.end();
        if (opened && !connected().contains(link.address) && bluetooth.audio.of(link.address) == 0) {
            acl(BluetoothDevice.ACTION_ACL_DISCONNECTED, link.address);
        }
    }

    private void acl(String action, long address) {
        bluetooth.sendAbout(new Intent(action).putExtra(BluetoothDevice.EXTRA_TRANSPORT, BluetoothDevice.TRANSPORT_BREDR), address);
    }

    /** The channel, and the record as btsock.h and BluetoothSocket.waitSocketSignal have it. */
    private static byte[] start(Link link, int channel) {
        ByteBuffer out = ByteBuffer.allocate(4 + 44).order(ByteOrder.nativeOrder());
        out.putInt(channel).putShort((short) 44);
        for (int shift = 40; shift >= 0; shift -= 8) {
            out.put((byte) (link.address >> shift));
        }
        out.putInt(channel).putInt(0).putShort((short) FRAME).putShort((short) FRAME);
        return out.putLong(link.uuid.getLeastSignificantBits()).putLong(link.uuid.getMostSignificantBits()).putLong(link.id).array();
    }

    /** The engine is gone. */
    void lost() {
        Link[] all;
        synchronized (links) {
            all = links.values().toArray(new Link[0]);
        }
        for (Link link : all) {
            closed(link);
        }
    }

    /** The devices an app has an open socket to. */
    Set<Long> connected() {
        Set<Long> result = new HashSet<>();
        synchronized (links) {
            for (Link link : links.values()) {
                synchronized (link) {
                    if (link.opened && !link.ended) {
                        result.add(link.address);
                    }
                }
            }
        }
        return result;
    }
}
