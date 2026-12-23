// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/**
 * The app's side of the engine's Bluetooth broker: commands and events as
 * engine/src/bluetooth_wire.h has them (natives in
 * art/windows/java/framework_bluetooth.cpp).
 */
final class HostBluetoothSource {
    // Commands.
    private static final int MAGIC = 0x31544241;
    static final int QUERY = 1;
    static final int SCAN = 2;
    static final int STOP_SCAN = 3;
    static final int BONDED = 4;
    static final int PAIR = 5;
    static final int TURN_ON = 6;
    static final int LOOK = 7;
    static final int STOP_LOOKING = 8;
    static final int DETAILS = 9;
    static final int AUDIO = 10;
    static final int CONNECT = 16;
    static final int DISCONNECT = 17;
    static final int DISCOVER = 18;
    static final int READ = 19;
    static final int WRITE = 20;
    static final int NOTIFY = 21;
    static final int OPEN_SOCKET = 32;
    static final int WRITE_SOCKET = 33;
    static final int MORE_SOCKET = 34;
    static final int CLOSE_SOCKET = 35;

    // Events.
    static final int STATE = 1;
    static final int ADVERT = 2;
    static final int SCAN_ENDED = 3;
    static final int BONDED_LIST = 4;
    static final int BOND = 5;
    static final int TURNED_ON = 6;
    static final int FOUND = 7;
    static final int LOOK_ENDED = 8;
    static final int DETAILS_LIST = 9;
    static final int AUDIO_LIST = 10;
    static final int CONNECTED = 16;
    static final int DISCONNECTED = 17;
    static final int SERVICES = 18;
    static final int READ_DONE = 19;
    static final int WRITE_DONE = 20;
    static final int NOTIFIED = 21;
    static final int MTU = 22;
    static final int SERVICES_CHANGED = 23;
    static final int SOCKET_OPENED = 32;
    static final int SOCKET_DATA = 33;
    static final int SOCKET_TAKEN = 34;
    static final int SOCKET_CLOSED = 35;

    static final int ON = 1;
    static final int OFF = 2;
    static final int NONE = 3;
    static final int REFUSED = 4;

    static final int LOW_ENERGY = 1;
    static final int CLASSIC = 2;

    static final int CONNECTABLE = 1;
    static final int SCANNABLE = 2;
    static final int RESPONSE = 4;
    static final int LONG = 8;

    static final int SCAN_REFUSED = 1;
    static final int SCAN_FAILED = 2;

    static final int UNKNOWN_TYPE = 2;
    /** Instead of an address type: the device is meant as a classic one. */
    static final int CLASSIC_TYPE = 3;
    static final int CHARACTERISTIC = 0;
    static final int DESCRIPTOR = 1;
    /** The most a characteristic or descriptor holds. */
    static final int MOST_VALUE = 512;

    private HostBluetoothSource() {}

    /** Whether the engine offers the PC's Bluetooth to this run (product runs). */
    static native boolean available();

    private static native boolean send(byte[] frame);

    /** The payload of the engine's next event, its kind and id in head; null when no more come. Waits; one thread calls it. */
    static native byte[] receive(int[] head);

    private static ByteBuffer frame(int verb, int id, int size) {
        return ByteBuffer.allocate(16 + size).order(ByteOrder.LITTLE_ENDIAN).putInt(MAGIC).putInt(verb).putInt(id).putInt(size);
    }

    static boolean send(int verb, int id) {
        return send(frame(verb, id, 0).array());
    }

    static boolean scan(boolean active, boolean extended) {
        return send(frame(SCAN, 0, 2).put(flag(active)).put(flag(extended)).array());
    }

    static boolean pair(long address, int type) {
        return send(frame(PAIR, 0, 9).putLong(address).put((byte) type).array());
    }

    static boolean connect(int id, long address, int type, boolean direct) {
        return send(frame(CONNECT, id, 10).putLong(address).put((byte) type).put(flag(direct)).array());
    }

    static boolean read(int id, int handle, int what, boolean authenticate) {
        return send(frame(READ, id, 4).putShort((short) handle).put((byte) what).put(flag(authenticate)).array());
    }

    static boolean write(int id, int handle, int what, boolean authenticate, int type, byte[] value) {
        return send(frame(WRITE, id, 5 + value.length).putShort((short) handle).put((byte) what).put(flag(authenticate)).put((byte) type)
                .put(value).array());
    }

    static boolean notify(int id, int handle, boolean on) {
        return send(frame(NOTIFY, id, 3).putShort((short) handle).put(flag(on)).array());
    }

    /** The class and services of a classic device; {@code fresh}: the device is asked. */
    static boolean details(long address, boolean fresh) {
        return send(frame(DETAILS, 0, 10).putLong(address).put((byte) CLASSIC_TYPE).put(flag(fresh)).array());
    }

    /** {@code channel} 0: the one of the service. */
    static boolean openSocket(int id, long address, boolean secure, int channel, java.util.UUID uuid) {
        return send(frame(OPEN_SOCKET, id, 26).putLong(address).put(flag(secure)).put((byte) channel).order(ByteOrder.BIG_ENDIAN)
                .putLong(uuid.getMostSignificantBits()).putLong(uuid.getLeastSignificantBits()).array());
    }

    static boolean writeSocket(int id, byte[] data, int size) {
        return send(frame(WRITE_SOCKET, id, size).put(data, 0, size).array());
    }

    static boolean moreSocket(int id, int bytes) {
        return send(frame(MORE_SOCKET, id, 4).putInt(bytes).array());
    }

    private static byte flag(boolean value) {
        return (byte) (value ? 1 : 0);
    }

    /** "AA:BB:CC:DD:EE:FF" as a number, 0 when it is none. */
    static long address(String text) {
        if (!android.bluetooth.BluetoothAdapter.checkBluetoothAddress(text)) {
            return 0;
        }
        return Long.parseLong(text.replace(":", ""), 16);
    }

    static String address(long value) {
        StringBuilder text = new StringBuilder(17);
        for (int shift = 40; shift >= 0; shift -= 8) {
            int part = (int) (value >> shift) & 0xFF;
            text.append(Character.toUpperCase(Character.forDigit(part >> 4, 16))).append(Character.toUpperCase(Character.forDigit(part & 15, 16)));
            if (shift != 0) {
                text.append(':');
            }
        }
        return text.toString();
    }
}
