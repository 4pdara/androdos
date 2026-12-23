// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothClass;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.IBluetoothManager;
import android.bluetooth.IBluetoothManagerCallback;
import android.content.AttributionSource;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.res.ApkAssets;
import android.content.res.XmlResourceParser;
import android.os.Binder;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Looper;
import android.os.ParcelUuid;
import android.os.RemoteException;
import android.os.SystemClock;

import org.xmlpull.v1.XmlPullParser;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;

/**
 * Host side of {@code IBluetoothManager} ({@code bluetooth_manager}) over the
 * PC's Bluetooth (art/framework/BLUETOOTH-HOST.md), after Android 16's
 * BluetoothManagerService, and what the other Bluetooth interfaces share: the
 * engine's events, the radio's state, the permissions, the devices seen.
 * {@link HostBluetoothAdapter} is {@code IBluetooth}, {@link HostBluetoothScan}
 * and {@link HostBluetoothGatt} the two Low Energy interfaces,
 * {@link HostBluetoothSockets} and {@link HostBluetoothAudio} are for classic devices.
 *
 * <p>Without a radio the service is absent ({@link HostServiceManager}), so an
 * app finds no adapter, as on a device without Bluetooth. Nothing is asked of
 * the engine until the app touches Bluetooth.
 *
 * <p>No device, name or address is recorded or printed, only states and counts.
 */
final class HostBluetooth extends IBluetoothManager.Default {
    static final String DESCRIPTOR = "android.bluetooth.IBluetoothManager";
    static final String SERVICE = "bluetooth_manager";
    /** Android's answer to an app that may not know the device's own address. */
    static final String NO_ADDRESS = "02:00:00:00:00:00";
    static final String NAME = "AndroDos";

    /** Windows says at once; a radio that wakes up may take a moment. */
    private static final long STATE_WAIT_MS = 3000;
    private static final long BONDED_WAIT_MS = 3000;
    private static final long BONDED_FRESH_MS = 2000;
    private static final long DETAILS_WAIT_MS = 3000;
    private static final int NO_RSSI = 127;
    /** Asking the user, then turning the radio on. */
    private static final long TURN_ON_WAIT_MS = 10 * 60 * 1000;
    /** Devices remembered; phones change their address every few minutes. */
    private static final int MOST_SEEN = 512;

    private static final Object LOCK = new Object();
    private static HostBluetooth instance;

    /** What is known about a device from its advertisements and Windows' list. */
    static final class Seen {
        final long address;
        int type = HostBluetoothSource.UNKNOWN_TYPE;
        String name;
        int kind;  // BluetoothDevice.DEVICE_TYPE_...
        int rssi;
        long heard = -1;  // elapsed realtime, ms
        boolean bonded;
        // Of a classic device.
        int deviceClass = BluetoothClass.Device.Major.UNCATEGORIZED;
        List<ParcelUuid> uuids;
        boolean detailsAsked;
        boolean detailed;  // the engine answered, or did not in time

        Seen(long address) {
            this.address = address;
        }
    }

    private final Binder binder = new Binder(DESCRIPTOR);
    private final HostBluetoothAdapter adapter = new HostBluetoothAdapter(this);
    final HostBluetoothScan scan = new HostBluetoothScan(this);
    final HostBluetoothGatt gatt = new HostBluetoothGatt(this);
    final HostBluetoothSockets sockets = new HostBluetoothSockets(this);
    final HostBluetoothAudio audio = new HostBluetoothAudio(this);
    private final Handler worker;
    private final Object lock = new Object();

    // Guarded by lock.
    private final List<IBluetoothManagerCallback> callbacks = new ArrayList<>();
    private final LinkedHashMap<Long, Seen> seen = new LinkedHashMap<>(64, 0.75f, true);  // the last used last
    private int state;  // HostBluetoothSource.ON, OFF or NONE; 0 until the engine said
    private int features;
    private boolean ended;
    private long bondedAt = -1;
    private boolean bondedAsked;
    private final Map<Long, Integer> bonding = new HashMap<>();
    private int turnedOn;  // answers so far
    private Boolean neverForLocation;
    private boolean looking;      // a search for classic devices, until its end was told
    private boolean lookStopped;  // the app ended it
    private boolean lookAgain;    // and started another meanwhile

    private HostBluetooth() {
        binder.attachInterface(this, DESCRIPTOR);
        worker = handler("AndroDos Bluetooth");
        Thread reader = new Thread(new Runnable() {
            @Override public void run() {
                read();
            }
        }, "AndroDos Bluetooth reader");
        reader.setDaemon(true);
        reader.start();
        HostBluetoothSource.send(HostBluetoothSource.QUERY, 0);
    }

    static Handler handler(String name) {
        HandlerThread thread = new HandlerThread(name);
        thread.setDaemon(true);
        thread.start();
        return new Handler(thread.getLooper());
    }

    /** The one of this process, or null when the engine offers none. */
    static HostBluetooth get() {
        if (!HostBluetoothSource.available()) {
            return null;
        }
        synchronized (LOCK) {
            if (instance == null) {
                instance = new HostBluetooth();
            }
            return instance;
        }
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    // ---- What the rest of the host asks.

    /** Whether this PC has Bluetooth; the first time it waits for Windows' answer. */
    static boolean present() {
        HostBluetooth bluetooth = get();
        int now = bluetooth == null ? HostBluetoothSource.NONE : bluetooth.state(true);
        return now == HostBluetoothSource.ON || now == HostBluetoothSource.OFF;
    }

    /** Whether Windows already said that there is none. Never waits. */
    static boolean absent() {
        if (!HostBluetoothSource.available()) {
            return true;
        }
        synchronized (LOCK) {
            if (instance == null) {
                return false;
            }
        }
        return instance.state(false) == HostBluetoothSource.NONE;
    }

    static boolean enabled() {
        HostBluetooth bluetooth = get();
        return bluetooth != null && bluetooth.state(true) == HostBluetoothSource.ON;
    }

    static boolean isFeature(String name) {
        return PackageManager.FEATURE_BLUETOOTH.equals(name) && can(HostBluetoothSource.CLASSIC)
                || PackageManager.FEATURE_BLUETOOTH_LE.equals(name) && can(HostBluetoothSource.LOW_ENERGY);
    }

    static Set<String> features() {
        Set<String> names = new TreeSet<>();
        if (can(HostBluetoothSource.CLASSIC)) {
            names.add(PackageManager.FEATURE_BLUETOOTH);
        }
        if (can(HostBluetoothSource.LOW_ENERGY)) {
            names.add(PackageManager.FEATURE_BLUETOOTH_LE);
        }
        return names;
    }

    private static boolean can(int feature) {
        return present() && (get().found() & feature) != 0;
    }

    private int found() {
        synchronized (lock) {
            return features;
        }
    }

    /** For ACTION_REQUEST_ENABLE: asks the user, turns Windows' radio on and waits (never on the main thread). */
    static boolean turnOn() {
        final HostBluetooth bluetooth = get();
        if (bluetooth == null || !bluetooth.allowed()) {
            return false;
        }
        synchronized (bluetooth.lock) {
            final int before = bluetooth.turnedOn;
            HostBluetoothSource.send(HostBluetoothSource.TURN_ON, 0);
            bluetooth.await(TURN_ON_WAIT_MS, new Condition() {
                @Override public boolean met() {
                    return bluetooth.turnedOn != before;
                }
            });
        }
        return enabled();
    }

    // ---- Permissions.

    /** Whether the app is one from before Android 12: its permissions came with the installation. */
    static boolean legacy() {
        return HostActivityLauncher.applicationInfo().targetSdkVersion < Build.VERSION_CODES.S;
    }

    private static void need(String permission, String before) {
        String needed = legacy() ? before : permission;
        if (!HostPermissions.holds(needed, android.os.Process.myUid())) {
            throw new SecurityException("Need " + needed + " permission for AttributionSource { uid = " + android.os.Process.myUid()
                    + ", packageName = " + HostActivityLauncher.packageName() + " }");
        }
    }

    static void needConnect() {
        need(Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.BLUETOOTH);
    }

    static void needScan() {
        need(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_ADMIN);
    }

    static boolean mayConnect() {
        try {
            needConnect();
            return true;
        } catch (SecurityException e) {
            return false;
        }
    }

    /**
     * Whether the user allows it, before the engine is asked for more than the
     * state. An app from before Android 12 never asks, so the user is asked
     * here: never on the main thread, and once in a run when the question is
     * closed without an answer (such an app looks for its device every few seconds).
     */
    boolean allowed() {
        String answer = HostDeviceAccess.check(HostDeviceAccess.BLUETOOTH);
        if (HostDeviceAccess.UNASKED.equals(answer) && legacy() && Looper.myLooper() != Looper.getMainLooper()
                && !HostDeviceAccess.undecided(HostDeviceAccess.BLUETOOTH)) {
            answer = HostDeviceAccess.ask(HostDeviceAccess.BLUETOOTH);
        }
        return HostDeviceAccess.ALLOWED.equals(answer);
    }

    /**
     * Whether scan results may reach the app: they can tell where it is, so
     * Android wants a location permission too, unless the manifest says that
     * they are not used for that.
     */
    boolean mayFind() {
        if (notForLocation()) {
            return true;
        }
        int uid = android.os.Process.myUid();
        return HostPermissions.holds(Manifest.permission.ACCESS_FINE_LOCATION, uid)
                || HostActivityLauncher.applicationInfo().targetSdkVersion < Build.VERSION_CODES.Q
                        && HostPermissions.holds(Manifest.permission.ACCESS_COARSE_LOCATION, uid);
    }

    /** {@code <uses-permission android:name="…BLUETOOTH_SCAN" android:usesPermissionFlags="neverForLocation"/>}. */
    boolean notForLocation() {
        synchronized (lock) {
            if (neverForLocation == null) {
                neverForLocation = !legacy() && neverForLocation(HostActivityLauncher.applicationInfo());
            }
            return neverForLocation;
        }
    }

    private static boolean neverForLocation(ApplicationInfo app) {
        try {
            ApkAssets assets = ApkAssets.loadFromPath(app.sourceDir);
            try (XmlResourceParser parser = assets.openXml("AndroidManifest.xml")) {
                for (int type = parser.next(); type != XmlPullParser.END_DOCUMENT; type = parser.next()) {
                    if (type != XmlPullParser.START_TAG || parser.getDepth() != 2 || !parser.getName().startsWith("uses-permission")) {
                        continue;
                    }
                    String name = null;
                    int flags = 0;
                    for (int i = 0; i < parser.getAttributeCount(); i++) {
                        if (parser.getAttributeNameResource(i) == android.R.attr.name) {
                            name = parser.getAttributeValue(i);
                        } else if (parser.getAttributeNameResource(i) == android.R.attr.usesPermissionFlags) {
                            flags = parser.getAttributeIntValue(i, 0);
                        }
                    }
                    if (Manifest.permission.BLUETOOTH_SCAN.equals(name)) {
                        return (flags & 0x00010000) != 0;
                    }
                }
            }
        } catch (java.io.IOException | org.xmlpull.v1.XmlPullParserException e) {
            HostLog.record("bluetooth.manifest " + e.getClass().getName());
        }
        return false;
    }

    // ---- The engine's events.

    private void read() {
        int[] head = new int[2];
        for (byte[] payload; (payload = HostBluetoothSource.receive(head)) != null;) {
            ByteBuffer in = ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN);
            try {
                switch (head[0]) {
                    case HostBluetoothSource.STATE: stateChanged(in.get(), in.get()); break;
                    case HostBluetoothSource.ADVERT: scan.advert(in); break;
                    case HostBluetoothSource.SCAN_ENDED: scan.ended(in.get()); break;
                    case HostBluetoothSource.BONDED_LIST: bondedList(in); break;
                    case HostBluetoothSource.BOND: bond(in.getLong(), in.get(), in.get()); break;
                    case HostBluetoothSource.TURNED_ON:
                        synchronized (lock) {
                            turnedOn++;
                            lock.notifyAll();
                        }
                        break;
                    case HostBluetoothSource.FOUND: found(in); break;
                    case HostBluetoothSource.LOOK_ENDED: lookEnded(); break;
                    case HostBluetoothSource.DETAILS_LIST: details(in); break;
                    case HostBluetoothSource.AUDIO_LIST: audio.list(in); break;
                    case HostBluetoothSource.SOCKET_OPENED:
                    case HostBluetoothSource.SOCKET_DATA:
                    case HostBluetoothSource.SOCKET_TAKEN:
                    case HostBluetoothSource.SOCKET_CLOSED: sockets.event(head[0], head[1], in); break;
                    default: gatt.event(head[0], head[1], in); break;
                }
            } catch (java.nio.BufferUnderflowException e) {
                HostLog.record("bluetooth.event short kind=" + head[0]);
            }
        }
        HostLog.record("bluetooth.source ended");
        synchronized (lock) {
            ended = true;
            lock.notifyAll();
        }
        stateChanged(HostBluetoothSource.OFF, 0);
        scan.ended(HostBluetoothSource.SCAN_FAILED);
        gatt.lost();
        sockets.lost();
        audio.lost();
        synchronized (lock) {
            lookAgain = false;
            if (!looking) {
                return;
            }
        }
        lookEnded();
    }

    private interface Condition {
        boolean met();
    }

    /** With lock held: waits until the condition is met, the engine is gone or the time is over. */
    private boolean await(long millis, Condition condition) {
        for (long now = SystemClock.elapsedRealtime(), end = now + millis; !condition.met() && !ended && now < end; now = SystemClock.elapsedRealtime()) {
            try {
                lock.wait(end - now);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                break;
            }
        }
        return condition.met();
    }

    private int state(boolean wait) {
        synchronized (lock) {
            if (wait && state == 0) {
                await(STATE_WAIT_MS, new Condition() {
                    @Override public boolean met() {
                        return state != 0;
                    }
                });
            }
            return state;
        }
    }

    private void stateChanged(final int now, int found) {
        if (now == HostBluetoothSource.REFUSED) {
            HostLog.record("bluetooth.refused");
            return;  // what was open ends with events of its own
        }
        final int before;
        synchronized (lock) {
            before = state;
            state = now;
            features = found;
            lock.notifyAll();
        }
        if (before == now) {
            return;
        }
        HostLog.record("bluetooth.state " + (now == HostBluetoothSource.ON ? "on" : now == HostBluetoothSource.OFF ? "off" : "none"));
        final boolean was = before == HostBluetoothSource.ON;
        final boolean is = now == HostBluetoothSource.ON;
        if (before == 0 || was == is) {
            return;  // the first answer is no change
        }
        worker.post(new Runnable() {
            @Override public void run() {
                switched(is);
            }
        });
    }

    /** Worker: Bluetooth was turned on or off in Windows. */
    private void switched(boolean on) {
        broadcastState(on ? BluetoothAdapter.STATE_OFF : BluetoothAdapter.STATE_ON,
                on ? BluetoothAdapter.STATE_TURNING_ON : BluetoothAdapter.STATE_TURNING_OFF);
        List<IBluetoothManagerCallback> targets;
        synchronized (lock) {
            targets = new ArrayList<>(callbacks);
            if (!on) {
                bondedAt = -1;
            }
        }
        for (IBluetoothManagerCallback callback : targets) {
            try {
                if (on) {
                    callback.onBluetoothServiceUp(adapter.asBinder());
                    callback.onBluetoothOn();
                } else {
                    callback.onBluetoothOff();
                    callback.onBluetoothServiceDown();
                }
            } catch (RemoteException e) {
                HostLog.record("bluetooth.callback " + e);
            }
        }
        broadcastState(on ? BluetoothAdapter.STATE_TURNING_ON : BluetoothAdapter.STATE_TURNING_OFF,
                on ? BluetoothAdapter.STATE_ON : BluetoothAdapter.STATE_OFF);
    }

    private static void broadcastState(int before, int now) {
        send(new Intent(BluetoothAdapter.ACTION_STATE_CHANGED).putExtra(BluetoothAdapter.EXTRA_PREVIOUS_STATE, before)
                .putExtra(BluetoothAdapter.EXTRA_STATE, now));
    }

    private static void send(Intent intent) {
        intent.addFlags(Intent.FLAG_RECEIVER_REGISTERED_ONLY | Intent.FLAG_RECEIVER_FOREGROUND);
        HostBroadcasts.deliver(intent, null, null, null, 0, null, null);
    }

    /** A broadcast about a device, for an app that may know it. */
    void sendAbout(final Intent intent, final long address) {
        worker.post(new Runnable() {
            @Override public void run() {
                if (mayConnect()) {
                    send(intent.putExtra(BluetoothDevice.EXTRA_DEVICE, device(address)));
                }
            }
        });
    }

    // ---- Devices.

    /** The entry of a device; made when there is none. With lock held. */
    private Seen entry(long address) {
        Seen entry = seen.get(address);
        if (entry == null) {
            entry = new Seen(address);
            seen.put(address, entry);
            for (Iterator<Seen> all = seen.values().iterator(); seen.size() > MOST_SEEN && all.hasNext();) {
                if (!all.next().bonded) {
                    all.remove();
                }
            }
        }
        return entry;
    }

    void heard(long address, int type, int rssi, String name) {
        synchronized (lock) {
            Seen entry = entry(address);
            if (type != HostBluetoothSource.UNKNOWN_TYPE) {
                entry.type = type;
            }
            entry.rssi = rssi;
            entry.heard = SystemClock.elapsedRealtime();
            if (name != null && !name.isEmpty()) {
                entry.name = name;
            }
            entry.kind |= BluetoothDevice.DEVICE_TYPE_LE;  // with classic: DEVICE_TYPE_DUAL
        }
    }

    /** The device answers as a classic one. */
    void classic(long address) {
        synchronized (lock) {
            entry(address).kind |= BluetoothDevice.DEVICE_TYPE_CLASSIC;
        }
    }

    /** The type of a device's address: what it advertised with, else what the app says, which is "public" when it does not know. */
    int type(long address, int said) {
        synchronized (lock) {
            Seen entry = seen.get(address);
            if (entry != null && entry.type != HostBluetoothSource.UNKNOWN_TYPE) {
                return entry.type;
            }
        }
        return said == BluetoothDevice.ADDRESS_TYPE_RANDOM ? 1 : HostBluetoothSource.UNKNOWN_TYPE;
    }

    /** The strength it was heard with less than ten seconds ago, or null. */
    Integer rssi(long address) {
        synchronized (lock) {
            Seen entry = seen.get(address);
            return entry == null || entry.heard < 0 || SystemClock.elapsedRealtime() - entry.heard > 10_000 ? null : entry.rssi;
        }
    }

    String name(long address) {
        bonded(false);
        synchronized (lock) {
            Seen entry = seen.get(address);
            return entry == null ? null : entry.name;
        }
    }

    int kind(long address) {
        bonded(false);
        synchronized (lock) {
            Seen entry = seen.get(address);
            return entry == null ? BluetoothDevice.DEVICE_TYPE_UNKNOWN : entry.kind;
        }
    }

    BluetoothDevice device(long address) {
        BluetoothAdapter own = BluetoothAdapter.getDefaultAdapter();
        String text = HostBluetoothSource.address(address);
        int type;
        synchronized (lock) {
            Seen entry = seen.get(address);
            type = entry == null ? HostBluetoothSource.UNKNOWN_TYPE : entry.type;
        }
        return type == BluetoothDevice.ADDRESS_TYPE_RANDOM ? own.getRemoteLeDevice(text, type) : own.getRemoteDevice(text);
    }

    // ---- Classic devices.

    /** A search as a phone does it; one at a time. */
    boolean startLooking() {
        String answer = HostDeviceAccess.check(HostDeviceAccess.BLUETOOTH);
        if (state(true) != HostBluetoothSource.ON || !mayFind()
                || !HostDeviceAccess.ALLOWED.equals(answer) && !(HostDeviceAccess.UNASKED.equals(answer) && legacy())) {
            return false;
        }
        synchronized (lock) {
            if (looking) {
                lookAgain |= lookStopped;
                return !ended;
            }
            looking = true;
        }
        look();
        return true;
    }

    private void look() {
        worker.post(new Runnable() {
            @Override public void run() {
                sendFound(new Intent(BluetoothAdapter.ACTION_DISCOVERY_STARTED), 0);
                boolean allowed = allowed();  // may ask the user
                synchronized (lock) {
                    if (allowed && !lookStopped && HostBluetoothSource.send(HostBluetoothSource.LOOK, 0)) {
                        return;
                    }
                }
                lookEnded();
            }
        });
    }

    void stopLooking() {
        synchronized (lock) {
            lookAgain = false;
            if (looking && !lookStopped) {
                lookStopped = true;
                HostBluetoothSource.send(HostBluetoothSource.STOP_LOOKING, 0);
            }
        }
    }

    boolean looking() {
        synchronized (lock) {
            return looking && (!lookStopped || lookAgain);
        }
    }

    private void lookEnded() {
        final boolean again;
        synchronized (lock) {
            again = lookAgain;
            looking = again;
            lookStopped = false;
            lookAgain = false;
        }
        worker.post(new Runnable() {
            @Override public void run() {
                sendFound(new Intent(BluetoothAdapter.ACTION_DISCOVERY_FINISHED), 0);
            }
        });
        if (again) {
            look();
        }
    }

    /** Worker: what a search tells goes to an app that may search. */
    private void sendFound(Intent intent, long address) {
        try {
            needScan();
        } catch (SecurityException e) {
            return;
        }
        if (mayFind()) {
            send(address == 0 ? intent : intent.putExtra(BluetoothDevice.EXTRA_DEVICE, device(address)));
        }
    }

    private void found(ByteBuffer in) {
        final long address = in.getLong();
        int deviceClass = in.getInt();
        int rssi = in.get();
        byte[] bytes = new byte[in.remaining()];
        in.get(bytes);
        String name = new String(bytes, StandardCharsets.UTF_8);
        boolean renamed;
        synchronized (lock) {
            if (lookStopped) {
                return;
            }
            Seen entry = entry(address);
            entry.kind |= BluetoothDevice.DEVICE_TYPE_CLASSIC;
            entry.deviceClass = deviceClass;
            if (rssi != NO_RSSI) {
                entry.rssi = rssi;
                entry.heard = SystemClock.elapsedRealtime();
            }
            renamed = !name.isEmpty() && !name.equals(entry.name);
            if (renamed) {
                entry.name = name;
            }
            name = entry.name;
        }
        final Intent intent = new Intent(BluetoothDevice.ACTION_FOUND).putExtra(BluetoothDevice.EXTRA_CLASS, new BluetoothClass(deviceClass));
        if (rssi != NO_RSSI) {
            intent.putExtra(BluetoothDevice.EXTRA_RSSI, (short) rssi);
        }
        if (name != null) {
            intent.putExtra(BluetoothDevice.EXTRA_NAME, name);
        }
        worker.post(new Runnable() {
            @Override public void run() {
                sendFound(intent, address);
            }
        });
        if (renamed) {
            sendAbout(new Intent(BluetoothDevice.ACTION_NAME_CHANGED).putExtra(BluetoothDevice.EXTRA_NAME, name), address);
        }
    }

    /** With lock held: the device, with what Windows remembers of a paired classic one; null: nothing is known. */
    private Seen detailed(long address) {
        final Seen entry = seen.get(address);
        if (entry != null && entry.bonded && (entry.kind & BluetoothDevice.DEVICE_TYPE_CLASSIC) != 0 && !entry.detailed) {
            if (!entry.detailsAsked) {
                entry.detailsAsked = HostBluetoothSource.details(address, false);
            }
            await(DETAILS_WAIT_MS, new Condition() {
                @Override public boolean met() {
                    return entry.detailed;
                }
            });
            entry.detailed = true;
        }
        return entry;
    }

    int deviceClass(long address) {
        bonded(false);
        synchronized (lock) {
            Seen entry = detailed(address);
            return entry == null ? BluetoothClass.Device.Major.UNCATEGORIZED : entry.deviceClass;
        }
    }

    /** null: not known. */
    List<ParcelUuid> uuids(long address) {
        bonded(false);
        synchronized (lock) {
            Seen entry = detailed(address);
            return entry == null || entry.uuids == null ? null : new ArrayList<>(entry.uuids);
        }
    }

    /** Asks the device; ACTION_UUID tells the answer, or what was known when there is none. */
    boolean fetchUuids(final long address, int transport) {
        if (address == 0 || state(true) != HostBluetoothSource.ON || transport == BluetoothDevice.TRANSPORT_LE
                || kind(address) == BluetoothDevice.DEVICE_TYPE_LE) {
            return false;
        }
        worker.post(new Runnable() {
            @Override public void run() {
                if (allowed()) {
                    HostBluetoothSource.details(address, true);
                }
            }
        });
        return true;
    }

    private void details(ByteBuffer in) {
        long address = in.getLong();
        boolean okay = in.get() == 0;
        boolean fresh = in.get() != 0;
        int deviceClass = in.getInt();
        List<ParcelUuid> uuids = new ArrayList<>();
        for (int count = in.getShort() & 0xFFFF; count > 0; count--) {
            uuids.add(new ParcelUuid(HostBluetoothGatt.uuid(in)));
        }
        synchronized (lock) {
            Seen entry = entry(address);
            if (okay) {
                entry.kind |= BluetoothDevice.DEVICE_TYPE_CLASSIC;
                entry.deviceClass = deviceClass;
                entry.uuids = uuids;
            } else {
                uuids = entry.uuids;
            }
            entry.detailed |= okay || !fresh;
            entry.detailsAsked &= fresh;
            lock.notifyAll();
        }
        if (fresh) {
            HostLog.record("bluetooth.services answered=" + okay);
            Intent intent = new Intent(BluetoothDevice.ACTION_UUID);
            if (uuids != null) {
                intent.putExtra(BluetoothDevice.EXTRA_UUID, uuids.toArray(new ParcelUuid[0]));
            }
            sendAbout(intent, address);
        }
    }

    // ---- Pairing.

    /** The devices paired in Windows; {@code fresh}: as it is now, else as last read. */
    List<Long> bonded(boolean fresh) {
        if (state(true) != HostBluetoothSource.ON) {
            return Collections.emptyList();
        }
        if (!HostDeviceAccess.ALLOWED.equals(HostDeviceAccess.check(HostDeviceAccess.BLUETOOTH))) {
            if (!legacy() || !fresh) {
                return Collections.emptyList();
            }
            if (Looper.myLooper() == Looper.getMainLooper()) {
                // An app from before Android 12 on its main thread: asked meanwhile, for the next time.
                worker.post(new Runnable() {
                    @Override public void run() {
                        allowed();
                    }
                });
                return Collections.emptyList();
            }
            if (!allowed()) {
                return Collections.emptyList();
            }
        }
        synchronized (lock) {
            final long asked = SystemClock.elapsedRealtime();
            if (bondedAt < 0 || fresh && asked - bondedAt > BONDED_FRESH_MS) {
                if (!bondedAsked) {
                    bondedAsked = HostBluetoothSource.send(HostBluetoothSource.BONDED, 0);
                }
                await(BONDED_WAIT_MS, new Condition() {
                    @Override public boolean met() {
                        return bondedAt >= asked;
                    }
                });
            }
            List<Long> result = new ArrayList<>();
            for (Seen entry : seen.values()) {
                if (entry.bonded) {
                    result.add(entry.address);
                }
            }
            return result;
        }
    }

    private void bondedList(ByteBuffer in) {
        synchronized (lock) {
            for (Seen entry : seen.values()) {
                entry.bonded = false;
            }
            for (int count = in.getShort() & 0xFFFF; count > 0; count--) {
                Seen entry = entry(in.getLong());
                int type = in.get();
                int kind = in.get();
                byte[] name = new byte[in.get() & 0xFF];
                in.get(name);
                entry.bonded = true;
                entry.kind = kind;
                if (type != HostBluetoothSource.UNKNOWN_TYPE) {
                    entry.type = type;
                }
                if (name.length != 0) {
                    entry.name = new String(name, StandardCharsets.UTF_8);
                }
            }
            bondedAsked = false;
            bondedAt = SystemClock.elapsedRealtime();
            lock.notifyAll();
        }
    }

    int bondState(long address) {
        bonded(false);
        synchronized (lock) {
            Integer changing = bonding.get(address);
            Seen entry = seen.get(address);
            return changing != null ? changing : entry != null && entry.bonded ? BluetoothDevice.BOND_BONDED : BluetoothDevice.BOND_NONE;
        }
    }

    boolean createBond(final long address, final int transport) {
        if (address == 0 || state(true) != HostBluetoothSource.ON || bondState(address) != BluetoothDevice.BOND_NONE) {
            return false;
        }
        worker.post(new Runnable() {
            @Override public void run() {
                if (allowed()) {
                    boolean classic = transport == BluetoothDevice.TRANSPORT_BREDR
                            || transport != BluetoothDevice.TRANSPORT_LE && (kind(address) & BluetoothDevice.DEVICE_TYPE_CLASSIC) != 0;
                    HostBluetoothSource.pair(address, classic ? HostBluetoothSource.CLASSIC_TYPE : type(address, 0));
                }
            }
        });
        return true;
    }

    private void bond(final long address, int type, int now) {
        int before;
        boolean classic;
        int after = BluetoothDevice.BOND_NONE + now;  // 10, 11, 12
        synchronized (lock) {
            Seen entry = entry(address);
            Integer changing = bonding.get(address);
            before = changing != null ? changing : entry.bonded ? BluetoothDevice.BOND_BONDED : BluetoothDevice.BOND_NONE;
            if (after == BluetoothDevice.BOND_BONDING) {
                bonding.put(address, after);
            } else {
                bonding.remove(address);
                entry.bonded = after == BluetoothDevice.BOND_BONDED;
            }
            if (type == HostBluetoothSource.CLASSIC_TYPE) {
                entry.kind |= BluetoothDevice.DEVICE_TYPE_CLASSIC;
            }
            classic = entry.bonded && (entry.kind & BluetoothDevice.DEVICE_TYPE_CLASSIC) != 0;
        }
        if (before == after) {
            return;
        }
        HostLog.record("bluetooth.bond " + before + " -> " + after);
        Intent intent = new Intent(BluetoothDevice.ACTION_BOND_STATE_CHANGED).putExtra(BluetoothDevice.EXTRA_BOND_STATE, after)
                .putExtra(BluetoothDevice.EXTRA_PREVIOUS_BOND_STATE, before);
        if (after == BluetoothDevice.BOND_NONE) {
            intent.putExtra(BluetoothDevice.EXTRA_UNBOND_REASON, BluetoothDevice.UNBOND_REASON_AUTH_FAILED);
        }
        sendAbout(intent, address);
        if (classic) {
            worker.post(new Runnable() {
                @Override public void run() {
                    HostBluetoothSource.details(address, true);  // as Android does after pairing
                }
            });
        }
    }

    // ---- IBluetoothManager.

    @Override
    public IBinder registerAdapter(IBluetoothManagerCallback callback) {
        synchronized (lock) {
            if (callback != null && !callbacks.contains(callback)) {
                callbacks.add(callback);
            }
        }
        boolean on = state(true) == HostBluetoothSource.ON;
        if (on) {
            worker.post(new Runnable() {
                @Override public void run() {
                    audio.ask();  // the app may wait for its headphones without asking a profile
                }
            });
        }
        return on ? adapter.asBinder() : null;
    }

    @Override
    public void unregisterAdapter(IBluetoothManagerCallback callback) {
        synchronized (lock) {
            callbacks.remove(callback);
        }
    }

    @Override
    public int getState() {
        return state(true) == HostBluetoothSource.ON ? BluetoothAdapter.STATE_ON : BluetoothAdapter.STATE_OFF;
    }

    /** Android 13 took this from apps; older ones may, and the user is asked by the engine. */
    @Override
    public boolean enable(AttributionSource source) {
        needConnect();
        if (getState() == BluetoothAdapter.STATE_ON) {
            return true;
        }
        if (HostActivityLauncher.applicationInfo().targetSdkVersion >= Build.VERSION_CODES.TIRAMISU) {
            HostLog.record("bluetooth.enable refused");
            return false;
        }
        worker.post(new Runnable() {
            @Override public void run() {
                if (allowed()) {
                    HostBluetoothSource.send(HostBluetoothSource.TURN_ON, 0);
                }
            }
        });
        return true;
    }

    /** Never: it would end what other programs of the PC do. */
    @Override
    public boolean disable(AttributionSource source, boolean persist) {
        needConnect();
        return false;
    }

    @Override
    public String getAddress(AttributionSource source) {
        needConnect();
        return NO_ADDRESS;
    }

    @Override
    public String getName(AttributionSource source) {
        needConnect();
        return NAME;
    }

    @Override
    public boolean isBleScanAvailable() {
        return false;  // only while Bluetooth is on
    }
}
