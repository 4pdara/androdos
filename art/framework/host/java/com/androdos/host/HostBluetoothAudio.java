// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.bluetooth.BluetoothA2dp;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothHeadset;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.IBluetoothA2dp;
import android.bluetooth.IBluetoothHeadset;
import android.content.AttributionSource;
import android.content.Intent;
import android.os.Binder;
import android.os.IBinder;
import android.os.SystemClock;

import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Which paired headphones Windows is connected to for sound, as the profiles
 * A2DP and HEADSET tell it (art/framework/BLUETOOTH-HOST.md, "Sound"). An app
 * cannot connect or disconnect them, and what Windows does not tell is not told.
 */
final class HostBluetoothAudio {
    private static final int MEDIA = 1;
    private static final int CALLS = 2;
    private static final long WAIT_MS = 3000;
    private static final long FRESH_MS = 2000;

    private final HostBluetooth bluetooth;
    private final IBinder a2dp = new Media().asBinder();
    private final IBinder headset = new Calls().asBinder();
    private final Object lock = new Object();

    // Guarded by lock.
    private Map<Long, Integer> connected = new HashMap<>();
    private long at = -1;
    private boolean asked;

    HostBluetoothAudio(HostBluetooth bluetooth) {
        this.bluetooth = bluetooth;
    }

    IBinder proxy(int profile) {
        return profile == BluetoothProfile.A2DP ? a2dp : profile == BluetoothProfile.HEADSET ? headset : null;
    }

    /** The profiles of a device as last told; never waits. */
    int of(long address) {
        synchronized (lock) {
            Integer profiles = connected.get(address);
            return profiles == null ? 0 : profiles;
        }
    }

    /** Asks the engine, which from then on tells every change. */
    void ask() {
        if (!HostDeviceAccess.ALLOWED.equals(HostDeviceAccess.check(HostDeviceAccess.BLUETOOTH))) {
            return;
        }
        synchronized (lock) {
            if (!asked) {
                asked = HostBluetoothSource.send(HostBluetoothSource.AUDIO, 0);
            }
        }
    }

    private Map<Long, Integer> now() {
        if (!HostBluetooth.enabled() || !HostDeviceAccess.ALLOWED.equals(HostDeviceAccess.check(HostDeviceAccess.BLUETOOTH))) {
            return new HashMap<>();
        }
        long started = SystemClock.elapsedRealtime();
        synchronized (lock) {
            if (at < 0 || started - at > FRESH_MS) {
                ask();
                for (long left; at < started && (left = started + WAIT_MS - SystemClock.elapsedRealtime()) > 0 && asked;) {
                    try {
                        lock.wait(left);
                    } catch (InterruptedException e) {
                        Thread.currentThread().interrupt();
                        break;
                    }
                }
            }
            return new HashMap<>(connected);
        }
    }

    private static int bit(int profile) {
        return profile == BluetoothProfile.A2DP ? MEDIA : profile == BluetoothProfile.HEADSET ? CALLS : 0;
    }

    private List<BluetoothDevice> devices(int profile) {
        HostBluetooth.needConnect();
        List<BluetoothDevice> result = new ArrayList<>();
        for (Map.Entry<Long, Integer> entry : now().entrySet()) {
            if ((entry.getValue() & bit(profile)) != 0) {
                result.add(bluetooth.device(entry.getKey()));
            }
        }
        return result;
    }

    /** Paired devices that are not connected are in no list: whether they have the profile is not known. */
    private List<BluetoothDevice> matching(int profile, int[] states) {
        HostBluetooth.needConnect();
        if (states != null) {
            for (int state : states) {
                if (state == BluetoothProfile.STATE_CONNECTED) {
                    return devices(profile);
                }
            }
        }
        return new ArrayList<>();
    }

    private int state(int profile, BluetoothDevice device) {
        HostBluetooth.needConnect();
        Integer profiles = device == null ? null : now().get(HostBluetoothSource.address(device.getAddress()));
        return profiles != null && (profiles & bit(profile)) != 0 ? BluetoothProfile.STATE_CONNECTED : BluetoothProfile.STATE_DISCONNECTED;
    }

    /** For {@code BluetoothAdapter.getProfileConnectionState}. */
    int state(int profile) {
        return bit(profile) != 0 && !devices(profile).isEmpty() ? BluetoothProfile.STATE_CONNECTED : BluetoothProfile.STATE_DISCONNECTED;
    }

    /** Reader thread: the engine's list. */
    void list(ByteBuffer in) {
        Map<Long, Integer> next = new HashMap<>();
        for (int count = in.getShort() & 0xFFFF; count > 0; count--) {
            long address = in.getLong();
            next.put(address, in.get() & (MEDIA | CALLS));
        }
        replace(next);
        for (long address : next.keySet()) {
            bluetooth.classic(address);
        }
    }

    /** The engine is gone. */
    void lost() {
        replace(new HashMap<Long, Integer>());
    }

    private void replace(Map<Long, Integer> next) {
        Map<Long, Integer> before;
        boolean first;
        synchronized (lock) {
            before = connected;
            first = at < 0;
            connected = next;
            at = SystemClock.elapsedRealtime();
            asked = false;
            lock.notifyAll();
        }
        if (first) {
            return;  // what was already so is no change
        }
        Set<Long> all = new HashSet<>(before.keySet());
        all.addAll(next.keySet());
        for (long address : all) {
            int was = before.containsKey(address) ? before.get(address) : 0;
            int is = next.containsKey(address) ? next.get(address) : 0;
            if (was == is) {
                continue;
            }
            HostLog.record("bluetooth.sound profiles=" + is);
            changed(address, (was & MEDIA) != 0, (is & MEDIA) != 0, BluetoothA2dp.ACTION_CONNECTION_STATE_CHANGED,
                    BluetoothProfile.EXTRA_STATE, BluetoothProfile.EXTRA_PREVIOUS_STATE);
            changed(address, (was & CALLS) != 0, (is & CALLS) != 0, BluetoothHeadset.ACTION_CONNECTION_STATE_CHANGED,
                    BluetoothProfile.EXTRA_STATE, BluetoothProfile.EXTRA_PREVIOUS_STATE);
            changed(address, was != 0, is != 0, BluetoothAdapter.ACTION_CONNECTION_STATE_CHANGED,
                    BluetoothAdapter.EXTRA_CONNECTION_STATE, BluetoothAdapter.EXTRA_PREVIOUS_CONNECTION_STATE);
        }
    }

    private void changed(long address, boolean was, boolean is, String action, String now, String before) {
        if (was != is) {
            bluetooth.sendAbout(new Intent(action).putExtra(now, is ? BluetoothProfile.STATE_CONNECTED : BluetoothProfile.STATE_DISCONNECTED)
                    .putExtra(before, was ? BluetoothProfile.STATE_CONNECTED : BluetoothProfile.STATE_DISCONNECTED), address);
        }
    }

    private final class Media extends IBluetoothA2dp.Default {
        private final Binder binder = new Binder("android.bluetooth.IBluetoothA2dp");

        Media() {
            binder.attachInterface(this, "android.bluetooth.IBluetoothA2dp");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public List<BluetoothDevice> getConnectedDevices(AttributionSource source) {
            return devices(BluetoothProfile.A2DP);
        }

        @Override
        public List<BluetoothDevice> getDevicesMatchingConnectionStates(int[] states, AttributionSource source) {
            return matching(BluetoothProfile.A2DP, states);
        }

        @Override
        public int getConnectionState(BluetoothDevice device, AttributionSource source) {
            return state(BluetoothProfile.A2DP, device);
        }
    }

    private final class Calls extends IBluetoothHeadset.Default {
        private final Binder binder = new Binder("android.bluetooth.IBluetoothHeadset");

        Calls() {
            binder.attachInterface(this, "android.bluetooth.IBluetoothHeadset");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public List<BluetoothDevice> getConnectedDevices(AttributionSource source) {
            return devices(BluetoothProfile.HEADSET);
        }

        @Override
        public List<BluetoothDevice> getDevicesMatchingConnectionStates(int[] states, AttributionSource source) {
            return matching(BluetoothProfile.HEADSET, states);
        }

        @Override
        public int getConnectionState(BluetoothDevice device, AttributionSource source) {
            return state(BluetoothProfile.HEADSET, device);
        }

        @Override
        public int getAudioState(BluetoothDevice device, AttributionSource source) {
            return BluetoothHeadset.STATE_AUDIO_DISCONNECTED;
        }
    }
}
