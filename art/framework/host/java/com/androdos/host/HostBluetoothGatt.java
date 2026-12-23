// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.BluetoothStatusCodes;
import android.bluetooth.IBluetoothGatt;
import android.bluetooth.IBluetoothGattCallback;
import android.bluetooth.IBluetoothGattServerCallback;
import android.content.AttributionSource;
import android.content.Intent;
import android.os.Binder;
import android.os.Handler;
import android.os.IBinder;
import android.os.ParcelUuid;
import android.os.RemoteException;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.UUID;

/**
 * Host side of {@code IBluetoothGatt} (art/framework/BLUETOOTH-HOST.md), after
 * Android 16's GattService: an app's connections to Low Energy devices, each a
 * connection of the engine. A client has a thread of its own for its callbacks,
 * so one that waits in a callback holds up no other. There is no GATT server.
 */
final class HostBluetoothGatt extends IBluetoothGatt.Default {
    static final String DESCRIPTOR = "android.bluetooth.IBluetoothGatt";
    private static final int GATT_ERROR = 133;
    private static final int PHY_1M = 1;
    private static final int TRANSPORT_CLASSIC = 1;
    /** What a device agrees to in the first place; Windows asks for more right after the connection. */
    private static final int FIRST_MTU = 23;
    private static final long MTU_WAIT_MS = 1500;
    private static final int MOST_CLIENTS = 32;

    /** A BluetoothGatt of the app. */
    private static final class Client {
        final int id;
        final IBluetoothGattCallback callback;
        final Handler handler;

        // Guarded by clients.
        int connection;  // the engine's; 0: none
        long address;
        String text;
        boolean direct;
        boolean connected;
        int mtu = FIRST_MTU;
        boolean mtuAsked;
        /** What was written last to a handle (its answer tells it again, for a second try with pairing). */
        final Map<Integer, byte[]> written = new HashMap<>();
        final Map<UUID, Integer> characteristics = new HashMap<>();
        List<Object[]> reliable;  // handle and value, between beginReliableWrite and the end
        int executing;            // answers a reliable write still waits for
        int executed;             // and how it went

        Client(int id, IBluetoothGattCallback callback) {
            this.id = id;
            this.callback = callback;
            this.handler = HostBluetooth.handler("AndroDos Bluetooth " + id);
        }
    }

    /** Something to tell an app; it ends on the client's thread. */
    private abstract static class Told {
        abstract void to(IBluetoothGattCallback callback, String address) throws RemoteException;
    }

    private final Binder binder = new Binder(DESCRIPTOR);
    private final HostBluetooth bluetooth;
    private final Map<Integer, Client> clients = new HashMap<>();
    private final Map<Integer, Client> connections = new HashMap<>();
    private int ids;
    private int connectionIds;

    HostBluetoothGatt(HostBluetooth bluetooth) {
        this.bluetooth = bluetooth;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static void tell(final Client client, final Told told) {
        final String address;
        synchronized (client) {
            address = client.text;
        }
        client.handler.post(new Runnable() {
            @Override public void run() {
                try {
                    told.to(client.callback, address);
                } catch (RemoteException | RuntimeException e) {  // a Binder call to the app would not end it either
                    HostLog.record("bluetooth.gatt " + e);
                }
            }
        });
    }

    private Client client(int id) {
        synchronized (clients) {
            return clients.get(id);
        }
    }

    /** The client's connection while it is connected, else 0. */
    private int connection(Client client) {
        synchronized (clients) {
            return client != null && client.connected ? client.connection : 0;
        }
    }

    // ---- Clients and connections.

    @Override
    public void registerClient(ParcelUuid uuid, final IBluetoothGattCallback callback, boolean eatt, AttributionSource source) {
        HostBluetooth.needConnect();
        final Client client;
        synchronized (clients) {
            client = clients.size() >= MOST_CLIENTS ? null : new Client(++ids, callback);
            if (client != null) {
                clients.put(client.id, client);
            }
        }
        if (client == null) {
            Thread thread = new Thread(new Runnable() {
                @Override public void run() {
                    try {
                        callback.onClientRegistered(GATT_ERROR, 0);
                    } catch (RemoteException e) {
                        HostLog.record("bluetooth.gatt " + e);
                    }
                }
            }, "AndroDos Bluetooth full");
            thread.setDaemon(true);
            thread.start();
            return;
        }
        tell(client, new Told() {
            @Override void to(IBluetoothGattCallback callback, String address) throws RemoteException {
                callback.onClientRegistered(BluetoothGatt.GATT_SUCCESS, client.id);
            }
        });
    }

    @Override
    public void unregisterClient(int id, AttributionSource source) {
        // Without the permission too, as all that ends something: on a phone taking it back ends the app, here
        // BluetoothGatt calls this by itself when the connection closes for that.
        Client client;
        int open;
        synchronized (clients) {
            client = clients.remove(id);
            open = client == null ? 0 : client.connection;
            if (client != null) {
                forget(client);
            }
        }
        if (open != 0) {
            HostBluetoothSource.send(HostBluetoothSource.DISCONNECT, open);
        }
        if (client != null) {
            client.handler.getLooper().quitSafely();
        }
    }

    /** With clients held: what the engine still says about the connection is for nobody. */
    private void forget(Client client) {
        connections.remove(client.connection);
        client.connection = 0;
        client.connected = false;
        client.mtu = FIRST_MTU;
        client.mtuAsked = false;
        client.written.clear();
        client.characteristics.clear();
        client.reliable = null;
        client.executing = 0;
    }

    @Override
    public void clientConnect(int id, String address, final int addressType, final boolean direct, final int transport, boolean opportunistic,
            int phy, AttributionSource source) {
        HostBluetooth.needConnect();
        final Client client = client(id);
        final long number = HostBluetoothSource.address(address);
        if (client == null || number == 0) {
            return;
        }
        synchronized (client) {
            client.text = address;
        }
        client.handler.post(new Runnable() {
            @Override public void run() {
                // An app from before Android 12: the user is asked now.
                if (transport == TRANSPORT_CLASSIC || !bluetooth.allowed() || !connect(client, number, addressType, direct)) {
                    changed(client, GATT_ERROR, false);
                }
            }
        });
    }

    private boolean connect(Client client, long address, int addressType, boolean direct) {
        int before;
        int now;
        synchronized (clients) {
            if (clients.get(client.id) != client) {
                return true;  // closed meanwhile
            }
            if (client.connected && client.address == address) {
                changed(client, BluetoothGatt.GATT_SUCCESS, true);
                return true;
            }
            before = client.connection;
            forget(client);
            now = ++connectionIds;
            client.connection = now;
            client.address = address;
            client.direct = direct;
            connections.put(now, client);
        }
        if (before != 0) {
            HostBluetoothSource.send(HostBluetoothSource.DISCONNECT, before);
        }
        HostLog.record("bluetooth.connect direct=" + direct);
        if (HostBluetoothSource.connect(now, address, bluetooth.type(address, addressType), direct)) {
            return true;
        }
        synchronized (clients) {
            if (client.connection == now) {
                forget(client);
            }
        }
        return false;
    }

    private static void changed(final Client client, final int status, final boolean connected) {
        HostLog.record("bluetooth.connection status=" + status + " connected=" + connected);
        tell(client, new Told() {
            @Override void to(IBluetoothGattCallback callback, String address) throws RemoteException {
                callback.onClientConnectionState(status, client.id, connected, address);
            }
        });
    }

    @Override
    public void clientDisconnect(int id, String address, AttributionSource source) {
        Client client = client(id);
        int open = 0;
        synchronized (clients) {
            if (client != null) {
                open = client.connection;
            }
        }
        if (open != 0) {
            HostBluetoothSource.send(HostBluetoothSource.DISCONNECT, open);
        } else if (client != null) {
            changed(client, BluetoothGatt.GATT_SUCCESS, false);
        }
    }

    @Override
    public void disconnectAll(AttributionSource source) {
        List<Integer> open;
        synchronized (clients) {
            open = new ArrayList<>(connections.keySet());
        }
        for (int connection : open) {
            HostBluetoothSource.send(HostBluetoothSource.DISCONNECT, connection);
        }
    }

    /** The devices the app is connected to. */
    Set<Long> connected() {
        Set<Long> result = new HashSet<>();
        synchronized (clients) {
            for (Client client : connections.values()) {
                if (client.connected) {
                    result.add(client.address);
                }
            }
        }
        return result;
    }

    @Override
    public List<BluetoothDevice> getDevicesMatchingConnectionStates(int[] states, AttributionSource source) {
        HostBluetooth.needConnect();
        List<BluetoothDevice> devices = new ArrayList<>();
        for (int state : states == null ? new int[0] : states) {
            if (state == BluetoothProfile.STATE_CONNECTED) {
                for (long address : connected()) {
                    devices.add(bluetooth.device(address));
                }
            }
        }
        return devices;
    }

    // ---- What the app asks a connected device.

    @Override
    public void discoverServices(int id, String address, AttributionSource source) {
        HostBluetooth.needConnect();
        Client client = client(id);
        int connection = connection(client);
        if (connection != 0) {
            HostBluetoothSource.send(HostBluetoothSource.DISCOVER, connection);
        } else if (client != null) {
            services(client, new ArrayList<BluetoothGattService>(), GATT_ERROR);
        }
    }

    @Override
    public void discoverServiceByUuid(int id, String address, ParcelUuid uuid, AttributionSource source) {
        discoverServices(id, address, source);
    }

    @Override
    public void readCharacteristic(int id, String address, int handle, int authentication, AttributionSource source) {
        HostBluetooth.needConnect();
        read(client(id), handle, HostBluetoothSource.CHARACTERISTIC, authentication);
    }

    @Override
    public void readUsingCharacteristicUuid(int id, String address, ParcelUuid uuid, int start, int end, int authentication, AttributionSource source) {
        HostBluetooth.needConnect();
        Client client = client(id);
        Integer handle;
        synchronized (clients) {
            handle = client == null || uuid == null ? null : client.characteristics.get(uuid.getUuid());
        }
        read(client, handle == null ? 0 : handle, HostBluetoothSource.CHARACTERISTIC, authentication);
    }

    @Override
    public void readDescriptor(int id, String address, int handle, int authentication, AttributionSource source) {
        HostBluetooth.needConnect();
        read(client(id), handle, HostBluetoothSource.DESCRIPTOR, authentication);
    }

    private void read(Client client, int handle, int what, int authentication) {
        int connection = connection(client);
        if (client != null && (connection == 0 || !HostBluetoothSource.read(connection, handle, what, authentication != 0))) {
            readDone(client, GATT_ERROR, handle, what, new byte[0]);
        }
    }

    @Override
    public int writeCharacteristic(int id, String address, int handle, int type, int authentication, byte[] value, AttributionSource source) {
        HostBluetooth.needConnect();
        final Client client = client(id);
        if (client == null || value == null) {
            return BluetoothStatusCodes.ERROR_UNKNOWN;
        }
        if (value.length > HostBluetoothSource.MOST_VALUE) {
            return BluetoothStatusCodes.ERROR_GATT_WRITE_NOT_ALLOWED;
        }
        synchronized (clients) {
            if (client.reliable != null) {
                // Sent when the app ends the reliable write; the device's echo is what was sent.
                client.reliable.add(new Object[] {handle, value.clone()});
                writeDone(client, BluetoothGatt.GATT_SUCCESS, handle, HostBluetoothSource.CHARACTERISTIC, value.clone());
                return BluetoothStatusCodes.SUCCESS;
            }
        }
        return write(client, handle, HostBluetoothSource.CHARACTERISTIC, authentication, type, value);
    }

    @Override
    public int writeDescriptor(int id, String address, int handle, int authentication, byte[] value, AttributionSource source) {
        HostBluetooth.needConnect();
        Client client = client(id);
        if (client == null || value == null) {
            return BluetoothStatusCodes.ERROR_UNKNOWN;
        }
        if (value.length > HostBluetoothSource.MOST_VALUE) {
            return BluetoothStatusCodes.ERROR_GATT_WRITE_NOT_ALLOWED;
        }
        return write(client, handle, HostBluetoothSource.DESCRIPTOR, authentication, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT, value);
    }

    private int write(Client client, int handle, int what, int authentication, int type, byte[] value) {
        int connection = connection(client);
        if (connection == 0) {
            return BluetoothStatusCodes.ERROR_DEVICE_NOT_CONNECTED;
        }
        synchronized (clients) {
            client.written.put(handle, value.clone());
        }
        int how = type == BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE || type == BluetoothGattCharacteristic.WRITE_TYPE_SIGNED ? type
                : BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT;
        return HostBluetoothSource.write(connection, handle, what, authentication != 0, how, value) ? BluetoothStatusCodes.SUCCESS
                : BluetoothStatusCodes.ERROR_UNKNOWN;
    }

    @Override
    public void registerForNotification(int id, String address, int handle, boolean enable, AttributionSource source) {
        HostBluetooth.needConnect();
        int connection = connection(client(id));
        if (connection != 0) {
            HostBluetoothSource.notify(connection, handle, enable);
        }
    }

    @Override
    public void beginReliableWrite(int id, String address, AttributionSource source) {
        HostBluetooth.needConnect();
        Client client = client(id);
        synchronized (clients) {
            if (client != null) {
                client.reliable = new ArrayList<>();
            }
        }
    }

    /** Windows has no reliable write for a client: the writes go out in their order, each with the device's answer. */
    @Override
    public void endReliableWrite(int id, String address, boolean execute, AttributionSource source) {
        HostBluetooth.needConnect();
        Client client = client(id);
        List<Object[]> writes = null;
        int connection = connection(client);
        synchronized (clients) {
            if (client != null) {
                writes = client.reliable;
                client.reliable = null;
                client.executed = BluetoothGatt.GATT_SUCCESS;
                client.executing = execute && writes != null && connection != 0 ? writes.size() : 0;
            }
        }
        if (client == null) {
            return;
        }
        if (!execute || writes == null || writes.isEmpty() || connection == 0) {
            executed(client, execute && connection == 0 ? GATT_ERROR : BluetoothGatt.GATT_SUCCESS);
            return;
        }
        for (Object[] write : writes) {
            HostBluetoothSource.write(connection, (Integer) write[0], HostBluetoothSource.CHARACTERISTIC, false,
                    BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT, (byte[]) write[1]);
        }
    }

    /** Windows does not tell the strength of a connection; the device's last advertisement does. */
    @Override
    public void readRemoteRssi(int id, String address, AttributionSource source) {
        HostBluetooth.needConnect();
        Client client = client(id);
        if (client == null) {
            return;
        }
        final Integer rssi = bluetooth.rssi(HostBluetoothSource.address(address));
        tell(client, new Told() {
            @Override void to(IBluetoothGattCallback callback, String to) throws RemoteException {
                callback.onReadRemoteRssi(to, rssi == null ? 0 : rssi, rssi == null ? GATT_ERROR : BluetoothGatt.GATT_SUCCESS);
            }
        });
    }

    /** Windows agrees on the size with the device by itself, right after the connection: the app is told what it is. */
    @Override
    public void configureMTU(int id, String address, int mtu, AttributionSource source) {
        HostBluetooth.needConnect();
        final Client client = client(id);
        if (client == null) {
            return;
        }
        final boolean known;
        synchronized (clients) {
            client.mtuAsked = true;
            known = client.mtu != FIRST_MTU || !client.connected;
        }
        client.handler.postDelayed(new Runnable() {
            @Override public void run() {
                mtuKnown(client);
            }
        }, known ? 0 : MTU_WAIT_MS);
    }

    private void mtuKnown(Client client) {
        final int mtu;
        final int status;
        synchronized (clients) {
            if (!client.mtuAsked) {
                return;
            }
            client.mtuAsked = false;
            mtu = client.mtu;
            status = client.connected ? BluetoothGatt.GATT_SUCCESS : GATT_ERROR;
        }
        tell(client, new Told() {
            @Override void to(IBluetoothGattCallback callback, String address) throws RemoteException {
                callback.onConfigureMTU(address, mtu, status);
            }
        });
    }

    @Override
    public void clientReadPhy(int id, String address, AttributionSource source) {
        HostBluetooth.needConnect();
        Client client = client(id);
        if (client != null) {
            tell(client, new Told() {
                @Override void to(IBluetoothGattCallback callback, String to) throws RemoteException {
                    callback.onPhyRead(to, PHY_1M, PHY_1M, BluetoothGatt.GATT_SUCCESS);
                }
            });
        }
    }

    @Override
    public void clientSetPreferredPhy(int id, String address, int send, int receive, int options, AttributionSource source) {
        HostBluetooth.needConnect();
        Client client = client(id);
        if (client != null) {
            tell(client, new Told() {
                @Override void to(IBluetoothGattCallback callback, String to) throws RemoteException {
                    callback.onPhyUpdate(to, PHY_1M, PHY_1M, BluetoothGatt.GATT_SUCCESS);
                }
            });
        }
    }

    @Override
    public int subrateModeRequest(int id, BluetoothDevice device, int mode, AttributionSource source) {
        HostBluetooth.needConnect();
        return BluetoothStatusCodes.FEATURE_NOT_SUPPORTED;
    }

    /** No GATT server: the app's openGattServer waits for this answer and returns null. */
    @Override
    public void registerServer(ParcelUuid uuid, final IBluetoothGattServerCallback callback, boolean eatt, AttributionSource source) {
        HostBluetooth.needConnect();
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                try {
                    callback.onServerRegistered(GATT_ERROR, 0);
                } catch (RemoteException e) {
                    HostLog.record("bluetooth.gatt " + e);
                }
            }
        }, "AndroDos Bluetooth server");
        thread.setDaemon(true);
        thread.start();
    }

    @Override
    public int sendNotification(int id, String address, int handle, boolean confirm, byte[] value, AttributionSource source) {
        HostBluetooth.needConnect();
        return BluetoothStatusCodes.ERROR_DEVICE_NOT_CONNECTED;
    }

    // ---- The engine's events (the reader's thread).

    void event(int kind, int connection, ByteBuffer in) {
        final Client client;
        synchronized (clients) {
            client = connections.get(connection);
        }
        if (client == null) {
            return;
        }
        switch (kind) {
            case HostBluetoothSource.CONNECTED: {
                int mtu = in.getShort() & 0xFFFF;
                synchronized (clients) {
                    client.connected = true;
                    client.mtu = mtu;
                }
                changed(client, BluetoothGatt.GATT_SUCCESS, true);
                bluetooth.sendAbout(new Intent(BluetoothDevice.ACTION_ACL_CONNECTED).putExtra(BluetoothDevice.EXTRA_TRANSPORT, BluetoothDevice.TRANSPORT_LE),
                        client.address);
                break;
            }
            case HostBluetoothSource.DISCONNECTED: disconnected(client, connection, in.get() & 0xFF); break;
            case HostBluetoothSource.SERVICES: {
                int status = in.get() & 0xFF;
                List<BluetoothGattService> services = services(in);
                synchronized (clients) {
                    client.characteristics.clear();
                    for (BluetoothGattService service : services) {
                        for (BluetoothGattCharacteristic characteristic : service.getCharacteristics()) {
                            if (!client.characteristics.containsKey(characteristic.getUuid())) {
                                client.characteristics.put(characteristic.getUuid(), characteristic.getInstanceId());
                            }
                        }
                    }
                }
                HostLog.record("bluetooth.services status=" + status + " count=" + services.size());
                services(client, services, status);
                break;
            }
            case HostBluetoothSource.READ_DONE: {
                int status = in.get() & 0xFF;
                int handle = in.getShort() & 0xFFFF;
                int what = in.get();
                readDone(client, status, handle, what, rest(in));
                break;
            }
            case HostBluetoothSource.WRITE_DONE: {
                int status = in.get() & 0xFF;
                int handle = in.getShort() & 0xFFFF;
                int what = in.get();
                byte[] value;
                boolean last = false;
                int result = status;
                synchronized (clients) {
                    if (client.executing > 0 && what == HostBluetoothSource.CHARACTERISTIC) {
                        client.executed = client.executed != BluetoothGatt.GATT_SUCCESS ? client.executed : status;
                        last = --client.executing == 0;
                        result = client.executed;
                        if (!last) {
                            return;
                        }
                    }
                    value = client.written.get(handle);
                }
                if (last) {
                    executed(client, result);
                } else {
                    writeDone(client, status, handle, what, value == null ? new byte[0] : value);
                }
                break;
            }
            case HostBluetoothSource.NOTIFIED: {
                final int handle = in.getShort() & 0xFFFF;
                final byte[] value = rest(in);
                tell(client, new Told() {
                    @Override void to(IBluetoothGattCallback callback, String address) throws RemoteException {
                        callback.onNotify(address, handle, value);
                    }
                });
                break;
            }
            case HostBluetoothSource.MTU:
                synchronized (clients) {
                    client.mtu = in.getShort() & 0xFFFF;
                }
                client.handler.post(new Runnable() {
                    @Override public void run() {
                        mtuKnown(client);
                    }
                });
                break;
            case HostBluetoothSource.SERVICES_CHANGED:
                tell(client, new Told() {
                    @Override void to(IBluetoothGattCallback callback, String address) throws RemoteException {
                        callback.onServiceChanged(address);
                    }
                });
                break;
            default: break;
        }
    }

    private void disconnected(Client client, int connection, int status) {
        boolean was;
        long address;
        synchronized (clients) {
            was = client.connected;
            address = client.address;
            if (was && !client.direct && status != BluetoothGatt.GATT_SUCCESS && status != GATT_ERROR) {
                // autoConnect: the engine connects again when the device is back.
                forget(client);
                client.connection = connection;
                connections.put(connection, client);
            } else {
                forget(client);
            }
        }
        changed(client, status, false);
        if (was) {
            bluetooth.sendAbout(new Intent(BluetoothDevice.ACTION_ACL_DISCONNECTED).putExtra(BluetoothDevice.EXTRA_TRANSPORT, BluetoothDevice.TRANSPORT_LE),
                    address);
        }
    }

    /** The engine is gone. */
    void lost() {
        Map<Integer, Client> open;
        synchronized (clients) {
            open = new HashMap<>(connections);
        }
        for (Map.Entry<Integer, Client> entry : open.entrySet()) {
            disconnected(entry.getValue(), entry.getKey(), GATT_ERROR);
        }
    }

    private static byte[] rest(ByteBuffer in) {
        byte[] value = new byte[in.remaining()];
        in.get(value);
        return value;
    }

    private static UUID uuid(ByteBuffer in) {
        ByteBuffer number = in.slice().order(ByteOrder.BIG_ENDIAN);
        UUID uuid = new UUID(number.getLong(), number.getLong());
        in.position(in.position() + 16);
        return uuid;
    }

    /** bluetooth_wire.h's services_event. */
    private static List<BluetoothGattService> services(ByteBuffer in) {
        List<BluetoothGattService> services = new ArrayList<>();
        for (int count = in.getShort() & 0xFFFF; count > 0; count--) {
            UUID uuid = uuid(in);
            int handle = in.getShort() & 0xFFFF;
            BluetoothGattService service = new BluetoothGattService(uuid, handle,
                    in.get() != 0 ? BluetoothGattService.SERVICE_TYPE_PRIMARY : BluetoothGattService.SERVICE_TYPE_SECONDARY);
            for (int included = in.get() & 0xFF; included > 0; included--) {
                UUID other = uuid(in);
                service.addIncludedService(new BluetoothGattService(other, in.getShort() & 0xFFFF, BluetoothGattService.SERVICE_TYPE_PRIMARY));
            }
            for (int characteristics = in.getShort() & 0xFFFF; characteristics > 0; characteristics--) {
                UUID name = uuid(in);
                int at = in.getShort() & 0xFFFF;
                BluetoothGattCharacteristic characteristic = new BluetoothGattCharacteristic(name, at, in.getShort() & 0xFF, 0);
                for (int descriptors = in.get() & 0xFF; descriptors > 0; descriptors--) {
                    UUID descriptor = uuid(in);
                    characteristic.addDescriptor(new BluetoothGattDescriptor(descriptor, in.getShort() & 0xFFFF, 0));
                }
                service.addCharacteristic(characteristic);
            }
            services.add(service);
        }
        return services;
    }

    private static void services(Client client, final List<BluetoothGattService> services, final int status) {
        tell(client, new Told() {
            @Override void to(IBluetoothGattCallback callback, String address) throws RemoteException {
                callback.onSearchComplete(address, services, status);
            }
        });
    }

    private static void readDone(Client client, final int status, final int handle, final int what, final byte[] value) {
        tell(client, new Told() {
            @Override void to(IBluetoothGattCallback callback, String address) throws RemoteException {
                if (what == HostBluetoothSource.CHARACTERISTIC) {
                    callback.onCharacteristicRead(address, status, handle, value);
                } else {
                    callback.onDescriptorRead(address, status, handle, value);
                }
            }
        });
    }

    private static void writeDone(Client client, final int status, final int handle, final int what, final byte[] value) {
        tell(client, new Told() {
            @Override void to(IBluetoothGattCallback callback, String address) throws RemoteException {
                if (what == HostBluetoothSource.CHARACTERISTIC) {
                    callback.onCharacteristicWrite(address, status, handle, value);
                } else {
                    callback.onDescriptorWrite(address, status, handle, value);
                }
            }
        });
    }

    private static void executed(Client client, final int status) {
        tell(client, new Told() {
            @Override void to(IBluetoothGattCallback callback, String address) throws RemoteException {
                callback.onExecuteWrite(address, status);
            }
        });
    }
}
