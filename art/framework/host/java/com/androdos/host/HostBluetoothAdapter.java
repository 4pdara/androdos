// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.PendingIntent;
import android.bluetooth.BluetoothClass;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.BluetoothStatusCodes;
import android.bluetooth.IBluetooth;
import android.bluetooth.IBluetoothA2dp;
import android.bluetooth.IBluetoothHeadset;
import android.bluetooth.OobData;
import android.content.AttributionSource;
import android.os.Binder;
import android.os.IBinder;
import android.os.ParcelUuid;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Host side of {@code IBluetooth}, the adapter while it is on
 * (art/framework/BLUETOOTH-HOST.md), after Android 16's AdapterService. The
 * devices are the ones paired in Windows; pairing asks the user in the engine.
 * Only what Windows' Low Energy client gives is here: advertising, classic
 * Bluetooth and the audio profiles answer as absent or not connected.
 */
final class HostBluetoothAdapter extends IBluetooth.Default {
    static final String DESCRIPTOR = "android.bluetooth.IBluetooth";
    private static final int SCAN_MODE_CONNECTABLE = 21;

    private final Binder binder = new Binder(DESCRIPTOR);
    private final HostBluetooth bluetooth;
    private final IBinder a2dp = new Media().asBinder();
    private final IBinder headset = new Calls().asBinder();

    HostBluetoothAdapter(HostBluetooth bluetooth) {
        this.bluetooth = bluetooth;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static long address(BluetoothDevice device) {
        return device == null ? 0 : HostBluetoothSource.address(device.getAddress());
    }

    // ---- The adapter.

    @Override
    public int getState() {
        return bluetooth.getState();
    }

    @Override
    public String getAddress(AttributionSource source) {
        return bluetooth.getAddress(source);
    }

    @Override
    public String getName(AttributionSource source) {
        return bluetooth.getName(source);
    }

    @Override
    public boolean setName(String name, AttributionSource source) {
        HostBluetooth.needConnect();
        return false;
    }

    @Override
    public int getScanMode(AttributionSource source) {
        HostBluetooth.needScan();
        return SCAN_MODE_CONNECTABLE;
    }

    @Override
    public int setScanMode(int mode, AttributionSource source) {
        HostBluetooth.needScan();
        return BluetoothStatusCodes.ERROR_UNKNOWN;
    }

    @Override
    public int setDiscoverableTimeout(long timeout, AttributionSource source) {
        HostBluetooth.needScan();
        return BluetoothStatusCodes.ERROR_UNKNOWN;
    }

    @Override
    public List<ParcelUuid> getUuids(AttributionSource source) {
        HostBluetooth.needConnect();
        return Collections.emptyList();
    }

    /** Classic Bluetooth's search. */
    @Override
    public boolean startDiscovery(AttributionSource source) {
        HostBluetooth.needScan();
        return false;
    }

    @Override
    public boolean cancelDiscovery(AttributionSource source) {
        HostBluetooth.needScan();
        return true;
    }

    @Override
    public boolean isDiscovering(AttributionSource source) {
        HostBluetooth.needScan();
        return false;
    }

    /** Filters, and batches of results, are the host's work ({@link HostBluetoothScan}). */
    @Override
    public boolean isOffloadedFilteringSupported() {
        return true;
    }

    @Override
    public boolean isOffloadedScanBatchingSupported() {
        return true;
    }

    @Override
    public int getLeMaximumAdvertisingDataLength() {
        return 31;
    }

    @Override
    public int getNameLengthForAdvertise(AttributionSource source) {
        HostBluetooth.needConnect();
        return HostBluetooth.NAME.length() + 2;
    }

    @Override
    public int isLeAudioSupported() {
        return BluetoothStatusCodes.FEATURE_NOT_SUPPORTED;
    }

    @Override
    public int isLeAudioBroadcastSourceSupported() {
        return BluetoothStatusCodes.FEATURE_NOT_SUPPORTED;
    }

    @Override
    public int isLeAudioBroadcastAssistantSupported() {
        return BluetoothStatusCodes.FEATURE_NOT_SUPPORTED;
    }

    @Override
    public int isDistanceMeasurementSupported(AttributionSource source) {
        return BluetoothStatusCodes.FEATURE_NOT_SUPPORTED;
    }

    @Override
    public int getOffloadedTransportDiscoveryDataScanSupported(AttributionSource source) {
        return BluetoothStatusCodes.FEATURE_NOT_SUPPORTED;
    }

    @Override
    public int isDualModeAudioEnabled(AttributionSource source) {
        return BluetoothStatusCodes.FEATURE_NOT_SUPPORTED;
    }

    @Override
    public int getMaxConnectedAudioDevices(AttributionSource source) {
        return 1;
    }

    // ---- Devices.

    @Override
    public List<BluetoothDevice> getBondedDevices(AttributionSource source) {
        HostBluetooth.needConnect();
        List<BluetoothDevice> devices = new ArrayList<>();
        for (long address : bluetooth.bonded(true)) {
            devices.add(bluetooth.device(address));
        }
        HostLog.record("bluetooth.bonded count=" + devices.size());
        return devices;
    }

    @Override
    public boolean createBond(BluetoothDevice device, int transport, AttributionSource source) {
        HostBluetooth.needConnect();
        return bluetooth.createBond(address(device));
    }

    @Override
    public boolean createBondOutOfBand(BluetoothDevice device, int transport, OobData p192, OobData p256, AttributionSource source) {
        HostBluetooth.needConnect();
        return false;
    }

    @Override
    public boolean cancelBondProcess(BluetoothDevice device, AttributionSource source) {
        HostBluetooth.needConnect();
        return false;
    }

    /** The pairing is Windows' and other programs' too: the user removes it there. */
    @Override
    public boolean removeBond(BluetoothDevice device, AttributionSource source) {
        HostBluetooth.needConnect();
        return false;
    }

    @Override
    public int getBondState(BluetoothDevice device, AttributionSource source) {
        HostBluetooth.needConnect();
        return bluetooth.bondState(address(device));
    }

    @Override
    public String getRemoteName(BluetoothDevice device, AttributionSource source) {
        HostBluetooth.needConnect();
        return bluetooth.name(address(device));
    }

    @Override
    public String getRemoteAlias(BluetoothDevice device, AttributionSource source) {
        HostBluetooth.needConnect();
        return bluetooth.name(address(device));
    }

    @Override
    public int setRemoteAlias(BluetoothDevice device, String name, AttributionSource source) {
        HostBluetooth.needConnect();
        return BluetoothStatusCodes.ERROR_UNKNOWN;
    }

    @Override
    public int getRemoteType(BluetoothDevice device, AttributionSource source) {
        HostBluetooth.needConnect();
        return bluetooth.kind(address(device));
    }

    @Override
    public int getRemoteClass(BluetoothDevice device, AttributionSource source) {
        HostBluetooth.needConnect();
        return BluetoothClass.Device.Major.UNCATEGORIZED;
    }

    @Override
    public List<ParcelUuid> getRemoteUuids(BluetoothDevice device, AttributionSource source) {
        HostBluetooth.needConnect();
        return null;
    }

    @Override
    public boolean fetchRemoteUuids(BluetoothDevice device, int transport, AttributionSource source) {
        HostBluetooth.needConnect();
        return false;
    }

    @Override
    public int getBatteryLevel(BluetoothDevice device, AttributionSource source) {
        HostBluetooth.needConnect();
        return BluetoothDevice.BATTERY_LEVEL_UNKNOWN;
    }

    @Override
    public int getConnectionState(BluetoothDevice device, AttributionSource source) {
        HostBluetooth.needConnect();
        return bluetooth.gatt.connected().contains(address(device)) ? BluetoothDevice.CONNECTION_STATE_CONNECTED
                : BluetoothDevice.CONNECTION_STATE_DISCONNECTED;
    }

    @Override
    public boolean canBondWithoutDialog(BluetoothDevice device, AttributionSource source) {
        return false;
    }

    // ---- The other interfaces.

    @Override
    public IBinder getBluetoothGatt() {
        return bluetooth.gatt.asBinder();
    }

    @Override
    public IBinder getBluetoothScan() {
        return bluetooth.scan.asBinder();
    }

    @Override
    public void unregAllGattClient(AttributionSource source) {
        HostBluetooth.needConnect();
        bluetooth.gatt.disconnectAll(source);
    }

    /** Sound goes to where Windows plays it; to an app no headset is connected. */
    @Override
    public IBinder getProfile(int profile) {
        return profile == BluetoothProfile.A2DP ? a2dp : profile == BluetoothProfile.HEADSET ? headset : null;
    }

    @Override
    public int startRfcommListener(String name, ParcelUuid uuid, PendingIntent intent, AttributionSource source) {
        HostBluetooth.needConnect();
        return BluetoothStatusCodes.RFCOMM_LISTENER_FAILED_TO_CREATE_SERVER_SOCKET;
    }

    private static final class Media extends IBluetoothA2dp.Default {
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
            return Collections.emptyList();
        }

        @Override
        public List<BluetoothDevice> getDevicesMatchingConnectionStates(int[] states, AttributionSource source) {
            return Collections.emptyList();
        }
    }

    private static final class Calls extends IBluetoothHeadset.Default {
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
            return Collections.emptyList();
        }

        @Override
        public List<BluetoothDevice> getDevicesMatchingConnectionStates(int[] states, AttributionSource source) {
            return Collections.emptyList();
        }

        @Override
        public int getAudioState(BluetoothDevice device, AttributionSource source) {
            return 10;  // BluetoothHeadset.STATE_AUDIO_DISCONNECTED
        }
    }
}
