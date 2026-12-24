// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.DeadObjectException;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;
import android.os.TransactionTooLargeException;

import java.lang.ref.ReferenceQueue;
import java.lang.ref.WeakReference;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.HashMap;
import java.util.IdentityHashMap;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Binder with the other processes of the device: this process's side of the
 * engine's hub (engine/src/binder_hub.h has the messages;
 * art/framework/SYSTEM-APPS.md "Processes of their own"). What
 * ProcessState and IPCThreadState do over the kernel driver:
 * <ul>
 * <li>objects of this process that others hold are kept alive here until the
 *     hub says that nobody holds them;</li>
 * <li>objects of others are {@link HostRemoteBinder}s, one for each object;</li>
 * <li>a call from another process runs with its caller's identity
 *     ({@code Binder.getCallingUid()}), which the hub gives, through the
 *     original {@code Binder.execTransact};</li>
 * <li>a call that comes back while a thread waits for an answer runs on that
 *     thread; one-way calls to one object run in order;</li>
 * <li>a file descriptor in a Parcel goes as Windows handles made for that
 *     message, which the engine moves to the other process.</li>
 * </ul>
 */
final class HostRemote {
    /** Of a call: only when the system process already runs. */
    static final int ONLY_RUNNING = 1;
    /** Processes have numbers from here; those below name a system user (1 and up), whoever runs it. */
    static final int FIRST_PROCESS = 1000;
    private static final long ENTRY = 1;
    /** The owner that marks a reference as a file descriptor. */
    private static final int DESCRIPTOR = 0;
    private static final int MAX_FILES = 64;
    private static final int CALL = 1, REPLY = 2, RELEASE = 3;
    private static final int WELCOME = 10, INCOMING = 11, ANSWER = 12, RELEASED = 13, GONE = 14, PEER = 15, PACKAGE = 16;
    private static final int OK = 0, DEAD = 1, FAILED = 2, UNKNOWN = 3;
    /** As the hub's limit of one message. */
    private static final int MAX_MESSAGE = 4 << 20;
    /** What one process may make this one keep of one-way calls that wait their turn. */
    private static final int MAX_WAITING = 16 << 20;

    private static native int[] binders(Parcel parcel);
    private static native IBinder binder(Parcel parcel, int offset);
    private static native long share(Parcel parcel, int offset);
    private static native void unshare(long handles);
    private static native int data(Parcel parcel, byte[] out, int at);
    private static native boolean fill(Parcel parcel, byte[] in, int at, int length, int[] offsets, Object[] binders);
    private static native void enter(int uid, int pid);
    private static native void leave();
    private static native String channel();

    /** An object of this process that others hold. */
    private static final class Export {
        final IBinder object;
        final long id;
        int sent;
        final ArrayDeque<Incoming> oneWay = new ArrayDeque<>();
        boolean running;

        Export(IBinder object, long id) {
            this.object = object;
            this.id = id;
        }
    }

    /** Keeps the count of one HostRemoteBinder after it is collected. */
    private static final class Held extends WeakReference<HostRemoteBinder> {
        final int owner;
        final long id;
        int received;

        Held(HostRemoteBinder object, int owner, long id) {
            super(object, collected);
            this.owner = owner;
            this.id = id;
        }
    }

    private static final class Incoming {
        int call;
        int source;
        int uid;
        int pid;
        int code;
        int flags;
        Export target;
        byte[] message;
        int at;
        int[] offsets;
        Object[] binders;
    }

    /** A call from here that waits for its answer. */
    private static final class Pending {
        final ArrayDeque<Incoming> nested = new ArrayDeque<>();
        boolean done;
        int status = DEAD;
        byte[] message;
        int at;
        int[] offsets;
        Object[] binders;
    }

    /** Another process, as the hub announced it. */
    static final class Peer {
        final int process;
        final int user;  // 1 and up: a system user; 0: an app
        final int uid;
        final String name;

        Peer(int process, int user, int uid, String name) {
            this.process = process;
            this.user = user;
            this.uid = uid;
            this.name = name;
        }
    }

    private static final Object LOCK = new Object();
    private static final Object WRITE = new Object();
    private static final ReferenceQueue<HostRemoteBinder> collected = new ReferenceQueue<>();
    private static final Map<Long, Export> exports = new HashMap<>();
    private static final IdentityHashMap<IBinder, Export> exported = new IdentityHashMap<>();
    private static final Map<String, Held> held = new HashMap<>();
    private static final Map<Integer, Pending> calls = new HashMap<>();
    private static final Map<Integer, Peer> peers = new HashMap<>();
    private static final Map<Integer, Integer> waiting = new HashMap<>();
    private static final ThreadLocal<ArrayDeque<Integer>> handling = new ThreadLocal<ArrayDeque<Integer>>() {
        @Override protected ArrayDeque<Integer> initialValue() {
            return new ArrayDeque<>();
        }
    };
    private static final CountDownLatch welcome = new CountDownLatch(1);
    private static final CountDownLatch ready = new CountDownLatch(1);
    private static final AtomicInteger threads = new AtomicInteger();
    private static final ThreadLocal<Integer> callers = new ThreadLocal<>();
    private static ExecutorService pool;
    private static long in;
    private static long out;
    private static int user;
    private static int self;
    private static int nextCall = 1;
    private static long nextObject = ENTRY + 1;
    private static boolean open;
    private static Method execTransact;
    private static Field nativePointer;

    private HostRemote() {}

    /** Whether the engine connected this process to others. */
    static boolean available() {
        synchronized (LOCK) {
            return open;
        }
    }

    /** The system user this process runs (1 and up), 0 in an app's process or without a hub. */
    static int user() {
        read();
        synchronized (LOCK) {
            return user;
        }
    }

    /** "IN OUT USER": the pipes from and to the hub. */
    private static void read() {
        synchronized (LOCK) {
            if (in != 0) {
                return;
            }
            String text = channel();
            String[] parts = text == null ? new String[0] : text.split(" ");
            if (parts.length == 3) {
                in = Long.parseLong(parts[0]);
                out = Long.parseLong(parts[1]);
                user = Integer.parseInt(parts[2]);
            }
        }
    }

    /** Connects; {@code entry} is this process's entry object ({@link HostPeer}). */
    static void connect(IBinder entry) {
        read();
        synchronized (LOCK) {
            if (in == 0 || open) {
                return;
            }
            try {
                execTransact = Binder.class.getDeclaredMethod("execTransact", int.class, long.class, long.class, int.class);
                execTransact.setAccessible(true);
                nativePointer = Parcel.class.getDeclaredField("mNativePtr");
                nativePointer.setAccessible(true);
            } catch (ReflectiveOperationException e) {
                throw new IllegalStateException("Binder", e);
            }
            pool = Executors.newCachedThreadPool(new ThreadFactory() {
                @Override public Thread newThread(Runnable task) {
                    Thread thread = new Thread(task, "binder:" + threads.incrementAndGet());
                    thread.setDaemon(true);
                    return thread;
                }
            });
            exports.put(ENTRY, new Export(entry, ENTRY));
            open = true;
        }
        thread("AndroDos binder", new Runnable() {
            @Override public void run() {
                receive();
            }
        });
        thread("AndroDos binder references", new Runnable() {
            @Override public void run() {
                releaseCollected();
            }
        });
    }

    private static void thread(String name, Runnable task) {
        Thread thread = new Thread(task, name);
        thread.setDaemon(true);
        thread.start();
    }

    /** From now on others' requests to the entry object are answered (the application is bound). */
    static void setReady() {
        ready.countDown();
    }

    /**
     * Runs a call of the platform's own (the account manager's to an
     * authenticator) with the system's identity, in a system app's process,
     * which is told of no other caller by that UID: the engine gives nobody 1000.
     */
    static void asSystem(Runnable task) {
        enter(android.os.Process.SYSTEM_UID, android.os.Process.myPid());
        try {
            task.run();
        } finally {
            leave();
        }
    }

    /** The process whose call this thread runs, as the hub named it; 0 outside a call. */
    static int callingProcess() {
        Integer process = callers.get();
        return process == null ? 0 : process;
    }

    /** The process that runs a system user now, or 0. */
    static int processOf(int systemUser) {
        synchronized (LOCK) {
            for (Peer p : peers.values()) {
                if (p.user == systemUser) {
                    return p.process;
                }
            }
        }
        return 0;
    }

    static Peer peer(int process) {
        synchronized (LOCK) {
            return peers.get(process);
        }
    }

    /** The processes of apps that run (known to system apps' processes only), or of system apps. */
    static java.util.List<Peer> peers(boolean apps) {
        java.util.List<Peer> list = new java.util.ArrayList<>();
        synchronized (LOCK) {
            for (Peer p : peers.values()) {
                if (apps == (p.user == 0)) {
                    list.add(p);
                }
            }
        }
        return list;
    }

    // Sending.

    private static ByteBuffer buffer(int size) {
        return ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN);
    }

    private static boolean send(ByteBuffer message) {
        synchronized (WRITE) {
            return HostChannel.send(out, message.array());
        }
    }

    /** A message of {@code header} bytes, then the parcel's references and data; counts what it exports. */
    private static ByteBuffer message(int header, Parcel parcel) throws RemoteException {
        int[] offsets = parcel == null ? new int[0] : binders(parcel);
        int size = parcel == null ? 0 : data(parcel, null, 0);
        long whole = (long) header + 4 + 16L * offsets.length + size;
        if (whole > MAX_MESSAGE) {
            throw new TransactionTooLargeException("data parcel size " + size + " bytes");
        }
        ByteBuffer message = buffer((int) whole);
        int at = header + 4;
        int count = 0;
        long[] files = share(parcel, offsets);
        for (int i = 0; i < offsets.length; i++) {
            int offset = offsets[i];
            IBinder object = binder(parcel, offset);
            int owner;
            long id;
            if (object == null) {
                owner = DESCRIPTOR;
                id = files[i];
            } else if (object instanceof HostRemoteBinder) {
                HostRemoteBinder remote = (HostRemoteBinder) object;
                if (!remote.isBinderAlive()) {
                    continue;  // read there as a null binder: the driver gives a dead one, which nobody can call either
                }
                owner = remote.owner;
                id = remote.id;
            } else {
                Export export = export(object);
                owner = self();
                id = export.id;
            }
            message.putInt(at, offset).putInt(at + 4, owner).putLong(at + 8, id);
            at += 16;
            count++;
        }
        message.putInt(header, count);
        if (count < offsets.length) {
            ByteBuffer less = buffer(at + size);
            System.arraycopy(message.array(), 0, less.array(), 0, at);
            message = less;
        }
        if (parcel != null && size > 0) {
            data(parcel, message.array(), at);
        }
        return message;
    }

    /** The handles of the file descriptors among a parcel's objects, made for the message they go in; 0 for a binder. */
    private static long[] share(Parcel parcel, int[] offsets) throws RemoteException {
        long[] files = new long[offsets.length];
        int count = 0;
        for (int i = 0; i < offsets.length; i++) {
            if (binder(parcel, offsets[i]) != null) {
                continue;
            }
            files[i] = ++count > MAX_FILES ? 0 : share(parcel, offsets[i]);
            if (files[i] == 0) {
                for (long made : files) {
                    unshare(made);
                }
                throw new RemoteException(count > MAX_FILES ? "Too many file descriptors" : "A file descriptor that cannot go to another process");
            }
        }
        return files;
    }

    private static int self() {
        boolean known = false;
        while (!known) {
            try {
                welcome.await();
                known = true;
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                break;
            }
        }
        synchronized (LOCK) {
            return self;
        }
    }

    private static Export export(IBinder object) {
        synchronized (LOCK) {
            Export export = exported.get(object);
            if (export == null) {
                export = new Export(object, nextObject++);
                exported.put(object, export);
                exports.put(export.id, export);
            }
            export.sent++;
            return export;
        }
    }

    /**
     * {@code IBinder.transact} on an object of another process. {@code owner}
     * is a process or, for the entry object ({@code id} 0), also a system user.
     */
    static boolean transact(int owner, long id, int code, Parcel data, Parcel reply, int flags, int options)
            throws RemoteException {
        if (!available()) {
            throw new DeadObjectException("No other process");
        }
        boolean oneWay = (flags & IBinder.FLAG_ONEWAY) != 0;
        ByteBuffer message = message(36, data);
        ArrayDeque<Integer> outer = handling.get();
        Pending pending = null;
        int number = 0;
        if (!oneWay) {
            pending = new Pending();
            synchronized (LOCK) {
                do {
                    number = nextCall++;
                } while (number == 0 || calls.containsKey(number));
                calls.put(number, pending);
            }
        }
        message.putInt(0, CALL).putInt(4, number).putInt(8, owner).putLong(12, id == 0 ? ENTRY : id).putInt(20, code)
                .putInt(24, flags).putInt(28, options).putInt(32, outer.isEmpty() ? 0 : outer.peekLast());
        if (!send(message)) {
            synchronized (LOCK) {
                calls.remove(number);
            }
            throw new DeadObjectException("The engine ended the connection");
        }
        if (oneWay) {
            return true;
        }
        boolean interrupted = false;
        for (;;) {
            Incoming nested = null;
            synchronized (pending) {
                while (!pending.done && pending.nested.isEmpty()) {
                    try {
                        pending.wait();
                    } catch (InterruptedException e) {
                        interrupted = true;  // a Binder call is not interrupted: kept for the caller
                    }
                }
                nested = pending.nested.pollFirst();
                if (nested == null) {
                    break;
                }
            }
            run(nested);
        }
        if (interrupted) {
            Thread.currentThread().interrupt();
        }
        switch (pending.status) {
            case OK:
                boolean read = reply == null || fill(reply, pending.message, pending.at, pending.message.length - pending.at,
                        pending.offsets, pending.binders);
                drop(pending.binders);
                if (!read) {
                    throw new RemoteException("Malformed answer");
                }
                return true;
            case UNKNOWN:
                return false;
            case DEAD:
                throw new DeadObjectException();
            default:
                throw new DeadObjectException("Transaction failed on small parcel; remote process probably died, but this could also be caused by running out of binder buffer space");
        }
    }

    /** A question to the engine (system apps' processes only). */
    static String ask(String question) {
        Parcel answer = Parcel.obtain();
        Pending pending = new Pending();
        byte[] text = question.getBytes(StandardCharsets.UTF_8);
        ByteBuffer message = buffer(40 + text.length);
        int number;
        synchronized (LOCK) {
            if (!open) {
                return "";
            }
            do {
                number = nextCall++;
            } while (number == 0 || calls.containsKey(number));
            calls.put(number, pending);
        }
        message.putInt(0, CALL).putInt(4, number);
        System.arraycopy(text, 0, message.array(), 40, text.length);
        if (!send(message)) {
            return "";
        }
        synchronized (pending) {
            while (!pending.done) {
                try {
                    pending.wait();
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    return "";
                }
            }
        }
        answer.recycle();
        return pending.status == OK
                ? new String(pending.message, pending.at, pending.message.length - pending.at, StandardCharsets.UTF_8) : "";
    }

    // Receiving.

    private static void receive() {
        try {
            for (byte[] message = HostChannel.receive(in); message != null; message = HostChannel.receive(in)) {
                received(message);
            }
        } catch (RuntimeException e) {
            System.err.println("ANDRODOS_REMOTE failed " + e);
        }
        ended();
    }

    private static void received(byte[] message) {
        ByteBuffer b = ByteBuffer.wrap(message).order(ByteOrder.LITTLE_ENDIAN);
        int kind = b.getInt();
        switch (kind) {
            case WELCOME:
                synchronized (LOCK) {
                    self = b.getInt();
                }
                welcome.countDown();
                break;
            case INCOMING:
                incoming(message, b);
                break;
            case ANSWER: {
                Pending pending;
                int number = b.getInt();
                synchronized (LOCK) {
                    pending = calls.remove(number);
                }
                int status = b.getInt();
                int count = b.getInt();
                int[] offsets = new int[count];
                Object[] binders = references(b, offsets);
                if (pending != null) {
                    synchronized (pending) {
                        pending.status = status;
                        pending.message = message;
                        pending.at = b.position();
                        pending.offsets = offsets;
                        pending.binders = binders;
                        pending.done = true;
                        pending.notifyAll();
                    }
                } else {
                    drop(binders);
                }
                break;
            }
            case RELEASED: {
                long id = b.getLong();
                int times = b.getInt();
                synchronized (LOCK) {
                    Export export = exports.get(id);
                    if (export != null && id != ENTRY) {
                        export.sent -= times;
                        if (export.sent <= 0) {
                            exports.remove(id);
                            exported.remove(export.object);
                        }
                    }
                }
                break;
            }
            case GONE:
                gone(b.getInt());
                break;
            case PEER: {
                Peer peer = new Peer(b.getInt(), b.getInt(), b.getInt(), text(b));
                synchronized (LOCK) {
                    peers.put(peer.process, peer);
                }
                HostPeer.arrived(peer);
                break;
            }
            case PACKAGE: {
                int uid = b.getInt();
                String[] app = text(b).split(" ");
                HostClients.add(uid, app[0], app[1]);
                break;
            }
            default:
                throw new IllegalStateException("message " + kind);
        }
    }

    private static String text(ByteBuffer b) {
        return new String(b.array(), b.position(), b.remaining(), StandardCharsets.UTF_8);
    }

    /** The objects of a message, resolved in the order messages come: a release after it cannot reach them first. */
    private static Object[] references(ByteBuffer b, int[] offsets) {
        Object[] binders = new Object[offsets.length];
        for (int i = 0; i < offsets.length; i++) {
            offsets[i] = b.getInt();
            int owner = b.getInt();
            long id = b.getLong();
            if (owner == DESCRIPTOR) {
                binders[i] = id;  // the handles, this process's own: fill() takes them
                continue;
            }
            synchronized (LOCK) {
                if (owner == self) {
                    Export export = exports.get(id);
                    binders[i] = export == null ? null : export.object;
                    continue;
                }
                String key = owner + ":" + id;
                Held entry = held.get(key);
                HostRemoteBinder object = entry == null ? null : entry.get();
                if (object == null) {
                    object = new HostRemoteBinder(owner, id);
                    entry = new Held(object, owner, id);
                    held.put(key, entry);
                }
                entry.received++;
                binders[i] = object;
            }
        }
        return binders;
    }

    /** The handles of a message that nobody reads. */
    private static void drop(Object[] binders) {
        for (int i = 0; binders != null && i < binders.length; i++) {
            if (binders[i] instanceof Long) {
                unshare((Long) binders[i]);
                binders[i] = null;
            }
        }
    }

    private static void incoming(byte[] message, ByteBuffer b) {
        final Incoming call = new Incoming();
        call.call = b.getInt();
        call.source = b.getInt();
        call.uid = b.getInt();
        call.pid = b.getInt();
        final long object = b.getLong();
        call.code = b.getInt();
        call.flags = b.getInt();
        int waits = b.getInt();
        call.offsets = new int[b.getInt()];
        call.binders = references(b, call.offsets);
        call.message = message;
        call.at = b.position();
        Pending pending = null;
        synchronized (LOCK) {
            call.target = exports.get(object);
            if (waits != 0) {
                pending = calls.get(waits);
            }
        }
        if (call.target == null) {
            drop(call.binders);
            reply(call, DEAD, null);
            return;
        }
        if (pending != null) {
            synchronized (pending) {
                if (!pending.done) {
                    pending.nested.addLast(call);
                    pending.notifyAll();
                    return;
                }
            }
        }
        if (call.call != 0) {
            pool.execute(new Runnable() {
                @Override public void run() {
                    HostRemote.run(call);
                }
            });
            return;
        }
        synchronized (LOCK) {
            int size = waiting.containsKey(call.source) ? waiting.get(call.source) : 0;
            if (size + message.length > MAX_WAITING) {
                HostLog.record("remote.oneway dropped from " + call.uid);
                drop(call.binders);
                return;
            }
            waiting.put(call.source, size + message.length);
            call.target.oneWay.addLast(call);
            if (call.target.running) {
                return;
            }
            call.target.running = true;
        }
        final Export target = call.target;
        pool.execute(new Runnable() {
            @Override public void run() {
                oneWay(target);
            }
        });
    }

    private static void oneWay(Export target) {
        for (;;) {
            Incoming next;
            synchronized (LOCK) {
                next = target.oneWay.pollFirst();
                if (next == null) {
                    target.running = false;
                    return;
                }
                Integer size = waiting.get(next.source);
                if (size != null) {
                    if (size <= next.message.length) {
                        waiting.remove(next.source);
                    } else {
                        waiting.put(next.source, size - next.message.length);
                    }
                }
            }
            run(next);
        }
    }

    /** Runs a call on this thread as its caller, and answers it. */
    private static void run(Incoming call) {
        if (call.target.id == ENTRY) {
            try {
                ready.await();
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }
        Parcel data = Parcel.obtain();
        Parcel reply = Parcel.obtain();
        ArrayDeque<Integer> outer = handling.get();
        int status = FAILED;
        Integer before = callers.get();  // a call that came while this thread waits in another
        callers.set(call.source);
        enter(call.uid, call.pid);
        outer.addLast(call.call);
        try {
            if (!fill(data, call.message, call.at, call.message.length - call.at, call.offsets, call.binders)) {
                HostLog.record("remote.malformed call from " + call.uid);
            } else if (call.target.object instanceof Binder) {
                // Exceptions go to the reply there, as on a device.
                status = (Boolean) execTransact.invoke(call.target.object, call.code, nativePointer.getLong(data),
                        nativePointer.getLong(reply), call.flags) ? OK : UNKNOWN;
            } else {
                status = call.target.object.transact(call.code, data, reply, call.flags) ? OK : UNKNOWN;
            }
        } catch (InvocationTargetException e) {
            if (e.getCause() instanceof Error) {
                Thread.UncaughtExceptionHandler handler = Thread.getDefaultUncaughtExceptionHandler();
                if (handler != null) {
                    handler.uncaughtException(Thread.currentThread(), e.getCause());
                }
            }
            HostLog.record("remote.call " + e.getCause());
        } catch (ReflectiveOperationException | RemoteException | RuntimeException e) {
            HostLog.record("remote.call " + e);
        } finally {
            outer.pollLast();
            leave();
            callers.set(before);
            drop(call.binders);  // where the data was malformed
        }
        if (call.call != 0) {
            reply(call, status, reply);
        }
        data.recycle();
        reply.recycle();
    }

    private static void reply(Incoming call, int status, Parcel reply) {
        if (call.call == 0) {
            return;
        }
        ByteBuffer message;
        try {
            message = message(12, status == OK ? reply : null);
        } catch (RemoteException e) {
            HostLog.record("remote.reply " + e);
            status = FAILED;
            message = buffer(16);
        }
        message.putInt(0, REPLY).putInt(4, call.call).putInt(8, status);
        send(message);
    }

    // The end of others, and of the connection.

    private static void gone(int process) {
        final Peer peer;
        final java.util.List<HostRemoteBinder> dead = new java.util.ArrayList<>();
        synchronized (LOCK) {
            peer = peers.remove(process);
            for (java.util.Iterator<Held> i = held.values().iterator(); i.hasNext(); ) {
                Held entry = i.next();
                if (entry.owner == process) {
                    HostRemoteBinder object = entry.get();
                    if (object != null) {
                        dead.add(object);
                    }
                    i.remove();
                }
            }
        }
        pool.execute(new Runnable() {
            @Override public void run() {
                for (HostRemoteBinder object : dead) {
                    object.died();
                }
                if (peer != null) {
                    HostPeer.gone(peer);
                }
            }
        });
    }

    private static void ended() {
        java.util.List<Pending> left;
        java.util.List<Integer> processes;
        synchronized (LOCK) {
            open = false;
            left = new java.util.ArrayList<>(calls.values());
            calls.clear();
            processes = new java.util.ArrayList<>(peers.keySet());
        }
        welcome.countDown();
        for (Pending pending : left) {
            synchronized (pending) {
                pending.done = true;
                pending.notifyAll();
            }
        }
        for (int process : processes) {
            gone(process);
        }
        HostLog.record("remote.ended");
        if (user() != 0) {
            // A system app's process lives while the engine keeps it: killed, as Android kills one.
            System.err.println("ANDRODOS_SYSTEM_PROCESS ended by the engine");
            System.err.flush();
            HostActivityLauncher.endSystemProcess();
        }
    }

    private static void releaseCollected() {
        for (;;) {
            Held entry;
            try {
                entry = (Held) collected.remove();
            } catch (InterruptedException e) {
                return;
            }
            int received;
            synchronized (LOCK) {
                String key = entry.owner + ":" + entry.id;
                if (held.get(key) == entry) {
                    held.remove(key);
                }
                if (!open) {
                    return;
                }
                received = entry.received;
            }
            send(buffer(20).putInt(0, RELEASE).putInt(4, entry.owner).putLong(8, entry.id).putInt(16, received));
        }
    }
}
