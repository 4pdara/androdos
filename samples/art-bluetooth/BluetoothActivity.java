// SPDX-License-Identifier: Apache-2.0
package com.androdos.bluetoothfixture;

import android.Manifest;
import android.app.Activity;
import android.app.PendingIntent;
import android.bluetooth.BluetoothA2dp;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothClass;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.BluetoothSocket;
import android.bluetooth.le.AdvertiseCallback;
import android.bluetooth.le.AdvertiseData;
import android.bluetooth.le.AdvertiseSettings;
import android.bluetooth.le.BluetoothLeAdvertiser;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanRecord;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelUuid;
import android.os.Parcelable;
import android.os.SystemClock;
import android.view.Gravity;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.Collections;
import java.util.List;
import java.util.Set;
import java.util.TreeSet;
import java.util.UUID;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;

/**
 * The Bluetooth fixture (art/framework/BLUETOOTH-HOST.md): asks for the
 * permission, then uses the framework's Low Energy and classic classes as apps do with
 * the engine's simulated devices (engine/src/bluetooth_simulated.cpp), and writes
 * what it saw to files/bluetooth.txt, one "name=value" a line, "end=1" last.
 * scripts/bluetooth-windows-tests.py sets the PC's side (the decision,
 * ANDRODOS_BLUETOOTH_TEST) and judges. Of any other device only the number is
 * written. A thread goes through the steps; the callbacks fill its queue.
 */
public class BluetoothActivity extends Activity {
    private static final String INTENT = "com.androdos.bluetoothfixture.FOUND";
    private static final UUID SERVICE = test(0), READABLE = test(1), WRITABLE = test(2), NOTIFYING = test(3), SECRET = test(4);
    private static final UUID DESCRIPTION = UUID.fromString("00002901-0000-1000-8000-00805f9b34fb");
    private static final UUID CONFIGURATION = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    private static final int ENABLE = 2;
    /** "AndroDos echo", the classic device: a service that sends back, one that never answers. */
    private static final String ECHO = "00:AD:D0:51:00:03";
    private static final UUID BACK = UUID.fromString("a9d05120-0000-4000-8000-00616e64726f"), SILENT = UUID.fromString("a9d05121-0000-4000-8000-00616e64726f");
    private static final UUID SOUND = UUID.fromString("0000110b-0000-1000-8000-00805f9b34fb");

    private final LinkedBlockingQueue<String> told = new LinkedBlockingQueue<>();
    private final StringBuilder report = new StringBuilder();
    private final StringBuilder states = new StringBuilder(), bonds = new StringBuilder(), links = new StringBuilder();
    private volatile int intents;
    private volatile BroadcastReceiver receiver;
    private BluetoothAdapter adapter;

    private static UUID test(int number) {
        return UUID.fromString("a9d0510" + number + "-0000-4000-8000-00616e64726f");
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        TextView view = new TextView(this);
        view.setBackgroundColor(Color.rgb(0x0d, 0x47, 0xa1));
        view.setTextColor(Color.WHITE);
        view.setTextSize(20);
        view.setGravity(Gravity.CENTER);
        view.setText("Bluetooth");
        setContentView(view);
        new Thread("fixture") {
            @Override public void run() {
                SystemClock.sleep(1500);
                try {
                    steps();
                } catch (Throwable e) {
                    e.printStackTrace();
                    say("failed", e.toString().replace('\n', ' '));
                }
                say("end", 1);
            }
        }.start();
    }

    private synchronized void say(String key, Object value) {
        report.append(key).append('=').append(value).append('\n');
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), "bluetooth.txt"))) {
            out.write(report.toString().getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            throw new IllegalStateException(e);
        }
    }

    /** The next thing told that starts so, without the start; null after so many seconds. What came before it is passed over. */
    private String next(String start, int seconds) throws InterruptedException {
        long end = SystemClock.elapsedRealtime() + seconds * 1000L;
        for (long left; (left = end - SystemClock.elapsedRealtime()) > 0;) {
            String heard = told.poll(left, TimeUnit.MILLISECONDS);
            if (heard != null && heard.startsWith(start)) {
                return heard.substring(start.length()).trim();
            }
        }
        return null;
    }

    private boolean held(String permission) {
        return checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] names, int[] results) {
        super.onRequestPermissionsResult(request, names, results);
        told.add("permissions");
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == ENABLE) {
            told.add("enabled " + (result == RESULT_OK ? "ok" : "no"));
        }
    }

    // ---- The steps.

    private void steps() throws Exception {
        boolean legacy = getApplicationInfo().targetSdkVersion < Build.VERSION_CODES.S;
        PackageManager packages = getPackageManager();
        adapter = getSystemService(BluetoothManager.class) == null ? null : getSystemService(BluetoothManager.class).getAdapter();
        say("features", packages.hasSystemFeature(PackageManager.FEATURE_BLUETOOTH) + " " + packages.hasSystemFeature(PackageManager.FEATURE_BLUETOOTH_LE));
        say("adapter", (adapter == null ? "null" : "there") + " " + (BluetoothAdapter.getDefaultAdapter() == null ? "null" : "there"));
        say("setting", android.provider.Settings.Global.getInt(getContentResolver(), "bluetooth_on", -1));
        if (adapter != null) {
            say("before", legacy ? "installed" : held(Manifest.permission.BLUETOOTH_SCAN) ? "held" : refused());
        }
        final String[] wanted = legacy ? new String[] {Manifest.permission.ACCESS_FINE_LOCATION}
                : new String[] {Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.BLUETOOTH_ADVERTISE};
        runOnUiThread(new Runnable() {
            @Override public void run() {
                requestPermissions(wanted, 1);
            }
        });
        next("permissions", 300);
        say("scan_permission", held(legacy ? Manifest.permission.BLUETOOTH_ADMIN : Manifest.permission.BLUETOOTH_SCAN));
        say("connect_permission", held(legacy ? Manifest.permission.BLUETOOTH : Manifest.permission.BLUETOOTH_CONNECT));
        if (adapter == null) {
            return;
        }
        if (!held(wanted[0])) {
            say("after", refused());
            return;
        }
        listen();
        facts();
        if (!adapter.isEnabled()) {
            say("scanner", adapter.getBluetoothLeScanner() == null ? "null" : "there");
            startActivityForResult(new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE), ENABLE);
            say("turned_on", next("enabled", 60) + " " + adapter.isEnabled());
            SystemClock.sleep(1000);
            say("states", states.toString().trim());
        }
        BluetoothDevice device = scan();
        if (device == null) {
            return;
        }
        others(device);
        gatt(device);
        classic();
        last(device, legacy);
    }

    /** "refused" when everything that needs a permission throws SecurityException. */
    private String refused() {
        int refused = 0;
        BluetoothDevice device = adapter.getRemoteDevice("F0:AD:D0:51:00:01");
        BluetoothLeScanner scanner = adapter.getBluetoothLeScanner();
        try {
            scanner.startScan(new Found("refused"));
        } catch (SecurityException e) {
            refused++;
        }
        try {
            adapter.getBondedDevices();
        } catch (SecurityException e) {
            refused++;
        }
        try {
            device.connectGatt(this, false, new Client("refused"));
        } catch (SecurityException e) {
            refused++;
        }
        try {
            device.createBond();
        } catch (SecurityException e) {
            refused++;
        }
        try {
            device.getName();
        } catch (SecurityException e) {
            refused++;
        }
        try {
            adapter.startDiscovery();
        } catch (SecurityException e) {
            refused++;
        }
        try {
            adapter.getRemoteDevice(ECHO).createInsecureRfcommSocketToServiceRecord(BACK).connect();
        } catch (SecurityException e) {
            refused++;
        } catch (IOException e) {
            // Not refused.
        }
        return refused == 7 ? "refused" : "open " + refused;
    }

    private void listen() {
        IntentFilter filter = new IntentFilter(BluetoothAdapter.ACTION_STATE_CHANGED);
        filter.addAction(BluetoothDevice.ACTION_BOND_STATE_CHANGED);
        filter.addAction(INTENT);
        filter.addAction(BluetoothAdapter.ACTION_DISCOVERY_STARTED);
        filter.addAction(BluetoothAdapter.ACTION_DISCOVERY_FINISHED);
        filter.addAction(BluetoothDevice.ACTION_FOUND);
        filter.addAction(BluetoothDevice.ACTION_UUID);
        filter.addAction(BluetoothDevice.ACTION_ACL_CONNECTED);
        filter.addAction(BluetoothDevice.ACTION_ACL_DISCONNECTED);
        filter.addAction(BluetoothA2dp.ACTION_CONNECTION_STATE_CHANGED);
        receiver = new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                if (INTENT.equals(intent.getAction())) {
                    List<ScanResult> found = intent.getParcelableArrayListExtra(BluetoothLeScanner.EXTRA_LIST_SCAN_RESULT);
                    intents += found == null ? 0 : found.size();
                } else if (BluetoothDevice.ACTION_BOND_STATE_CHANGED.equals(intent.getAction())) {
                    bonds.append(' ').append(intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, -1));
                } else if (BluetoothAdapter.ACTION_STATE_CHANGED.equals(intent.getAction())) {
                    states.append(' ').append(intent.getIntExtra(BluetoothAdapter.EXTRA_STATE, -1));
                } else {
                    heard(intent);
                }
            }
        };
        registerReceiver(receiver, filter, Context.RECEIVER_EXPORTED);
    }

    /** What is told about the classic device. */
    private void heard(Intent intent) {
        String action = intent.getAction();
        BluetoothDevice device = intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
        if (BluetoothAdapter.ACTION_DISCOVERY_STARTED.equals(action)) {
            told.add("search started");
        } else if (BluetoothAdapter.ACTION_DISCOVERY_FINISHED.equals(action)) {
            told.add("search finished");
        } else if (device == null || !ECHO.equals(device.getAddress())) {
            return;
        } else if (BluetoothDevice.ACTION_FOUND.equals(action)) {
            BluetoothClass of = intent.getParcelableExtra(BluetoothDevice.EXTRA_CLASS);
            String name = intent.getStringExtra(BluetoothDevice.EXTRA_NAME);
            told.add((name == null ? "search nameless " : "search found ") + name + "|" + Integer.toHexString(of.getDeviceClass()) + "|"
                    + intent.getShortExtra(BluetoothDevice.EXTRA_RSSI, Short.MIN_VALUE) + "|" + device.getType() + "|" + device.getBondState());
        } else if (BluetoothDevice.ACTION_UUID.equals(action)) {
            Parcelable[] all = intent.getParcelableArrayExtra(BluetoothDevice.EXTRA_UUID);
            boolean sound = false;
            for (int i = 0; all != null && i < all.length; i++) {
                sound |= SOUND.equals(((ParcelUuid) all[i]).getUuid());
            }
            told.add("uuids " + (all == null ? -1 : all.length) + " " + sound);
        } else if (BluetoothA2dp.ACTION_CONNECTION_STATE_CHANGED.equals(action)) {
            told.add("sound " + intent.getIntExtra(BluetoothProfile.EXTRA_PREVIOUS_STATE, -1) + " " + intent.getIntExtra(BluetoothProfile.EXTRA_STATE, -1));
        } else {
            links.append(BluetoothDevice.ACTION_ACL_CONNECTED.equals(action) ? " on" : " off");
        }
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (receiver != null) {
            unregisterReceiver(receiver);
        }
    }

    private void facts() {
        say("enabled", adapter.isEnabled() + " " + adapter.getState());
        say("address", adapter.getAddress());
        say("bonded", adapter.getBondedDevices().size());
        say("advertises", adapter.isMultipleAdvertisementSupported());
        say("audio", adapter.getProfileConnectionState(BluetoothProfile.A2DP) + " " + adapter.getProfileConnectionState(BluetoothProfile.HEADSET));
        say("disabled", adapter.disable());
    }

    private final class Found extends ScanCallback {
        final String name;

        Found(String name) {
            this.name = name;
        }

        @Override public void onScanResult(int type, ScanResult result) {
            found.add(result.getDevice().getAddress());
            results++;
            last = result;
            told.add(name + " result " + type);
        }

        @Override public void onBatchScanResults(List<ScanResult> all) {
            for (ScanResult result : all) {
                found.add(result.getDevice().getAddress());
            }
            told.add(name + " batch " + all.size());
        }

        @Override public void onScanFailed(int error) {
            this.error = error;
            told.add(name + " failed " + error);
        }

        final Set<String> found = Collections.synchronizedSet(new TreeSet<String>());
        volatile int results, error;
        volatile ScanResult last;
    }

    private BluetoothDevice scan() throws InterruptedException {
        final BluetoothLeScanner scanner = adapter.getBluetoothLeScanner();
        List<ScanFilter> ours = Collections.singletonList(new ScanFilter.Builder().setServiceUuid(new ParcelUuid(SERVICE)).build());
        ScanSettings fast = new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build();
        final Found one = new Found("one");
        scanner.startScan(ours, fast, one);
        String first = next("one", 200);  // the user of an app for Android 11 is asked now
        say("scan", first == null ? "none" : first);
        if (one.last == null) {
            scanner.stopScan(one);
            return null;
        }
        SystemClock.sleep(1000);
        ScanResult result = one.last;
        ScanRecord record = result.getScanRecord();
        byte[] maker = record.getManufacturerSpecificData(0xFFFF);
        say("found", record.getDeviceName() + "|" + result.getDevice().getName() + "|" + result.getRssi() + "|" + result.isConnectable() + "|" + result.isLegacy()
                + "|" + record.getServiceUuids() + "|" + (maker == null ? -1 : maker.length) + "|" + result.getDevice().getBondState());
        say("filtered", one.found.size());

        // A second scan beside the first one, for all devices, in batches.
        Found batches = new Found("batches");
        scanner.startScan(null, new ScanSettings.Builder().setReportDelay(1000).build(), batches);
        String size = next("batches batch", 15);
        say("batch", size == null ? "none" : Integer.parseInt(size) > 2 ? "many" : size);
        say("all", batches.found.size());
        scanner.stopScan(batches);

        Found once = new Found("once");
        scanner.startScan(ours, new ScanSettings.Builder().setCallbackType(ScanSettings.CALLBACK_TYPE_FIRST_MATCH).build(), once);
        String match = next("once", 15);
        SystemClock.sleep(1000);
        say("first_match", match + " " + once.results);
        scanner.stopScan(once);

        PendingIntent pending = PendingIntent.getBroadcast(this, 0, new Intent(INTENT).setPackage(getPackageName()), PendingIntent.FLAG_MUTABLE);
        say("intent", scanner.startScan(ours, fast, pending));
        for (int i = 0; i < 60 && intents == 0; i++) {
            SystemClock.sleep(250);
        }
        scanner.stopScan(pending);
        say("intents", intents > 0 ? "some" : "none");

        scanner.stopScan(one);
        SystemClock.sleep(500);
        int before = one.results;
        SystemClock.sleep(1000);
        say("stopped", one.results == before ? "quiet" : "more came");
        return result.getDevice();
    }

    /** What is not offered answers as on a device without it. */
    private void others(BluetoothDevice device) throws InterruptedException, IOException {
        BluetoothLeAdvertiser advertiser = adapter.getBluetoothLeAdvertiser();
        if (advertiser != null && held(Manifest.permission.BLUETOOTH_ADVERTISE)) {
            advertiser.startAdvertising(new AdvertiseSettings.Builder().build(), new AdvertiseData.Builder().build(), new AdvertiseCallback() {
                @Override public void onStartSuccess(AdvertiseSettings settings) {
                    told.add("advertising started");
                }

                @Override public void onStartFailure(int error) {
                    told.add("advertising failed");
                }
            });
            say("advertising", next("advertising", 30));
        }
        say("socket", connect(device.createInsecureRfcommSocketToServiceRecord(SERVICE)).equals("connected") ? "connected" : "failed");
        BluetoothGatt gatt = adapter.getRemoteDevice("F0:AD:D0:51:00:09").connectGatt(this, false, new Client("absent"), BluetoothDevice.TRANSPORT_LE);
        String state = next("absent state", 60);
        say("absent", state == null ? "no answer" : state.endsWith(" 0") && !state.startsWith("0") ? "failed" : state);
        gatt.close();
    }

    // ---- The connection.

    private final class Client extends BluetoothGattCallback {
        final String name;
        volatile int notified;
        volatile boolean ordered = true;
        volatile String lost;
        private int value = -1;

        Client(String name) {
            this.name = name;
        }

        private void tell(String what) {
            told.add(name + " " + what);
        }

        @Override public void onConnectionStateChange(BluetoothGatt gatt, int status, int state) {
            if (state == BluetoothProfile.STATE_DISCONNECTED) {
                lost = status + " " + state;
            }
            tell("state " + status + " " + state);
        }

        @Override public void onServicesDiscovered(BluetoothGatt gatt, int status) {
            tell("services " + status);
        }

        @Override public void onServiceChanged(BluetoothGatt gatt) {
            tell("changed");
        }

        @Override public void onCharacteristicRead(BluetoothGatt gatt, BluetoothGattCharacteristic of, byte[] bytes, int status) {
            tell("read " + status + " " + text(bytes));
        }

        @Override public void onCharacteristicWrite(BluetoothGatt gatt, BluetoothGattCharacteristic of, int status) {
            tell("written " + status);
        }

        @Override public void onDescriptorRead(BluetoothGatt gatt, BluetoothGattDescriptor of, int status, byte[] bytes) {
            tell("description " + status + " " + text(bytes));
        }

        @Override public void onDescriptorWrite(BluetoothGatt gatt, BluetoothGattDescriptor of, int status) {
            tell("configured " + status);
        }

        @Override public void onCharacteristicChanged(BluetoothGatt gatt, BluetoothGattCharacteristic of, byte[] bytes) {
            int now = bytes.length == 1 && NOTIFYING.equals(of.getUuid()) ? bytes[0] & 0xFF : -1;
            ordered &= now != -1 && (value == -1 || now == (value + 1 & 0xFF));
            value = now;
            notified++;
        }

        @Override public void onMtuChanged(BluetoothGatt gatt, int mtu, int status) {
            tell("mtu " + status + " " + mtu);
        }

        @Override public void onReadRemoteRssi(BluetoothGatt gatt, int rssi, int status) {
            tell("rssi " + status + " " + rssi);
        }
    }

    private static String text(byte[] bytes) {
        return bytes == null ? "null" : new String(bytes, StandardCharsets.UTF_8);
    }

    private static BluetoothGattCharacteristic of(BluetoothGatt gatt, UUID uuid) {
        return gatt.getService(SERVICE).getCharacteristic(uuid);
    }

    private static int write(BluetoothGatt gatt, String value, int type) {
        return gatt.writeCharacteristic(of(gatt, WRITABLE), value.getBytes(StandardCharsets.UTF_8), type);
    }

    private static final int ANSWERED = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT, UNANSWERED = BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE;

    private void gatt(BluetoothDevice device) throws InterruptedException {
        Client client = new Client("gatt");
        BluetoothGatt gatt = device.connectGatt(this, false, client, BluetoothDevice.TRANSPORT_LE);
        say("connected", next("gatt state", 60));
        say("connection", getSystemService(BluetoothManager.class).getConnectionState(device, BluetoothProfile.GATT) + " "
                + getSystemService(BluetoothManager.class).getConnectedDevices(BluetoothProfile.GATT).size());
        gatt.discoverServices();
        say("discovered", next("gatt services", 30));
        StringBuilder services = new StringBuilder();
        for (BluetoothGattService service : gatt.getServices()) {
            services.append(services.length() == 0 ? "" : " ").append(service.getUuid().toString().substring(4, 8)).append(':');
            for (BluetoothGattCharacteristic each : service.getCharacteristics()) {
                services.append(each.getUuid().toString().substring(4, 8)).append('/').append(each.getProperties()).append('/').append(each.getDescriptors().size()).append(',');
            }
        }
        say("services", services);

        gatt.readCharacteristic(of(gatt, READABLE));
        say("read", next("gatt read", 30));
        say("write", write(gatt, "hello", ANSWERED) + " " + next("gatt written", 30));
        gatt.readCharacteristic(of(gatt, WRITABLE));
        say("written", next("gatt read", 30));
        say("write_unanswered", write(gatt, "again and again", UNANSWERED) + " " + next("gatt written", 30));
        gatt.readCharacteristic(of(gatt, WRITABLE));
        say("written_unanswered", next("gatt read", 30));
        gatt.readDescriptor(of(gatt, WRITABLE).getDescriptor(DESCRIPTION));
        say("description", next("gatt description", 30));
        say("not_readable", gatt.readCharacteristic(of(gatt, NOTIFYING)));
        gatt.requestMtu(517);
        say("mtu", next("gatt mtu", 30));

        say("listening", configure(gatt, true));
        SystemClock.sleep(1500);
        say("notified", client.notified < 3 ? "few" : client.ordered ? "in order" : "out of order");
        say("silenced", configure(gatt, false));
        int before = client.notified;
        SystemClock.sleep(700);
        say("silence", client.notified == before ? "quiet" : "more came");

        // The device keeps this one for a paired PC: the framework pairs and reads again.
        gatt.readCharacteristic(of(gatt, SECRET));
        say("secret", next("gatt read", 120));
        SystemClock.sleep(500);
        say("bonds", bonds.toString().trim());
        Set<BluetoothDevice> bonded = adapter.getBondedDevices();
        say("paired", bonded.size() + " " + device.getBondState() + " " + bonded.contains(device));

        write(gatt, "again", ANSWERED);
        say("changed", next("gatt changed", 30) == null ? "no" : "yes");
        gatt.discoverServices();
        next("gatt services", 30);
        write(gatt, "bye", ANSWERED);
        say("gone", next("gatt state", 30));
        gatt.close();

        gatt = device.connectGatt(this, false, new Client("second"), BluetoothDevice.TRANSPORT_LE);
        next("second state", 60);
        gatt.disconnect();
        say("disconnected", next("second state", 30));
        gatt.close();
    }

    private String configure(BluetoothGatt gatt, boolean on) throws InterruptedException {
        BluetoothGattCharacteristic of = of(gatt, NOTIFYING);
        boolean set = gatt.setCharacteristicNotification(of, on);
        int asked = gatt.writeDescriptor(of.getDescriptor(CONFIGURATION),
                on ? BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE : BluetoothGattDescriptor.DISABLE_NOTIFICATION_VALUE);
        return set + " " + asked + " " + next("gatt configured", 30);
    }

    // ---- The classic device.

    private void classic() throws Exception {
        BluetoothDevice echo = adapter.getRemoteDevice(ECHO);
        told.clear();
        say("search", adapter.startDiscovery() + " " + (next("search started", 30) != null));
        say("searched", next("search found", 30));
        say("searching", adapter.isDiscovering());
        say("search_ended", (next("search finished", 60) != null) + " " + adapter.isDiscovering());
        // As apps do before a new one.
        adapter.startDiscovery();
        next("search found", 30);
        boolean stopped = adapter.cancelDiscovery(), started = adapter.startDiscovery();
        say("search_again", stopped + " " + started + " " + (next("search finished", 5) != null) + " " + (next("search found", 30) != null));
        adapter.cancelDiscovery();
        say("search_stopped", next("search finished", 5) != null);

        say("known_services", echo.getUuids() == null ? "null" : "some");
        say("services_asked", echo.fetchUuidsWithSdp() + " " + next("uuids", 60));

        // Without pairing.
        links.setLength(0);
        BluetoothSocket socket = echo.createInsecureRfcommSocketToServiceRecord(BACK);
        socket.connect();
        say("socket_open", socket.isConnected() + " " + socket.getRemoteDevice().equals(echo) + " " + echo.getBondState());
        InputStream in = socket.getInputStream();
        OutputStream out = socket.getOutputStream();
        out.write("hello".getBytes(StandardCharsets.UTF_8));
        say("echo", new String(read(in, 5), StandardCharsets.UTF_8));
        out.write(new byte[] {1, 2, 3});
        SystemClock.sleep(1000);
        say("available", in.available() + " " + read(in, 3)[2] + " " + in.available());
        say("much", much(in, out));
        out.write("bye".getBytes(StandardCharsets.UTF_8));
        say("device_closed", failure(in));
        String write = "written";
        try {
            out.write(1);
        } catch (IOException e) {
            write = "failed";
        }
        say("write_after", write);
        socket.close();
        SystemClock.sleep(500);
        say("links", links.toString().trim());

        // One that never answers, closed from another thread; one that is not there; a server.
        final BluetoothSocket silent = echo.createInsecureRfcommSocketToServiceRecord(SILENT);
        new Thread("closes") {
            @Override public void run() {
                SystemClock.sleep(1500);
                try {
                    silent.close();
                } catch (IOException e) {
                    say("failed", e.toString());
                }
            }
        }.start();
        long before = SystemClock.elapsedRealtime();
        String ended = connect(silent);
        long took = SystemClock.elapsedRealtime() - before;
        say("closed_meanwhile", ended + (took < 1000 ? " early" : took > 10000 ? " late" : ""));
        say("no_service", connect(echo.createInsecureRfcommSocketToServiceRecord(UUID.fromString("00001101-0000-1000-8000-00805f9b34fb"))));
        try {
            adapter.listenUsingRfcommWithServiceRecord("fixture", BACK).close();
            say("server", "open");
        } catch (IOException e) {
            say("server", "failed");
        }

        // A secure one pairs first; paired headphones connect for sound.
        final BluetoothProfile[] proxies = new BluetoothProfile[3];
        BluetoothProfile.ServiceListener listener = new BluetoothProfile.ServiceListener() {
            @Override public void onServiceConnected(int profile, BluetoothProfile proxy) {
                proxies[profile] = proxy;
                told.add("proxy");
            }

            @Override public void onServiceDisconnected(int profile) {}
        };
        say("proxies", adapter.getProfileProxy(this, listener, BluetoothProfile.A2DP) + " " + adapter.getProfileProxy(this, listener, BluetoothProfile.HEADSET) + " "
                + (next("proxy", 30) != null) + " " + (next("proxy", 30) != null));
        say("sound_before", sound(proxies, echo));
        bonds.setLength(0);
        final BluetoothSocket secure = echo.createRfcommSocketToServiceRecord(BACK);
        secure.connect();
        say("sound_changed", next("sound", 30));
        say("secure", bonds.toString().trim() + " " + echo.getBondState() + " " + adapter.getBondedDevices().size());
        say("sound", sound(proxies, echo));
        say("device", echo.getName() + "|" + echo.getType() + "|" + Integer.toHexString(echo.getBluetoothClass().getDeviceClass()) + "|"
                + echo.getBluetoothClass().hasService(BluetoothClass.Service.RENDER) + "|" + (echo.getUuids() == null ? -1 : echo.getUuids().length));
        new Thread("closes") {
            @Override public void run() {
                SystemClock.sleep(1000);
                try {
                    secure.close();
                } catch (IOException e) {
                    say("failed", e.toString());
                }
            }
        }.start();
        say("closed_reading", failure(secure.getInputStream()));
        adapter.closeProfileProxy(BluetoothProfile.A2DP, proxies[BluetoothProfile.A2DP]);
        adapter.closeProfileProxy(BluetoothProfile.HEADSET, proxies[BluetoothProfile.HEADSET]);
    }

    /** Of A2DP and HEADSET: how many are connected, and whether this one is. */
    private String sound(BluetoothProfile[] proxies, BluetoothDevice device) {
        BluetoothProfile media = proxies[BluetoothProfile.A2DP], calls = proxies[BluetoothProfile.HEADSET];
        return media.getConnectedDevices().size() + " " + media.getConnectionState(device) + " " + adapter.getProfileConnectionState(BluetoothProfile.A2DP) + " "
                + calls.getConnectedDevices().size() + " " + calls.getConnectionState(device) + " " + adapter.getProfileConnectionState(BluetoothProfile.HEADSET);
    }

    private static byte[] read(InputStream in, int size) throws IOException {
        byte[] bytes = new byte[size];
        for (int have = 0; have < size;) {
            have += in.read(bytes, have, size - have);
        }
        return bytes;
    }

    /** Only to see how it goes. */
    private static String connect(BluetoothSocket socket) throws IOException {
        try {
            socket.connect();
            return "connected";
        } catch (IOException e) {
            return e.getMessage();
        } finally {
            socket.close();
        }
    }

    private static String failure(InputStream in) {
        try {
            return "read " + in.read();
        } catch (IOException e) {
            return e.getMessage();
        }
    }

    /** More than fits anywhere on the way, while the reader is late: nothing may be lost, and nothing out of order. */
    private static String much(InputStream in, final OutputStream out) throws Exception {
        final int size = 600_000;
        final byte[] sent = new byte[size];
        new java.util.Random(1).nextBytes(sent);
        final boolean[] written = new boolean[1];
        Thread writer = new Thread("writes") {
            @Override public void run() {
                try {
                    out.write(sent);
                    written[0] = true;
                } catch (IOException e) {
                    // Told by the result.
                }
            }
        };
        writer.start();
        SystemClock.sleep(1500);
        boolean waited = !written[0];
        boolean same = java.util.Arrays.equals(sent, read(in, size));
        writer.join(10_000);
        return (waited ? "waited " : "did not wait ") + (same ? "same " : "other ") + written[0];
    }

    // ---- The end: a scan, a connection with its notifications and a socket are open while the script acts.

    private void last(BluetoothDevice device, boolean legacy) throws Exception {
        Client client = new Client("last");
        BluetoothGatt gatt = device.connectGatt(this, false, client, BluetoothDevice.TRANSPORT_LE);
        next("last state", 60);
        gatt.discoverServices();
        next("last services", 30);
        BluetoothGattCharacteristic of = of(gatt, NOTIFYING);
        gatt.setCharacteristicNotification(of, true);
        gatt.writeDescriptor(of.getDescriptor(CONFIGURATION), BluetoothGattDescriptor.ENABLE_INDICATION_VALUE);
        next("last configured", 30);
        Found open = new Found("open");
        adapter.getBluetoothLeScanner().startScan(open);
        next("open result", 30);
        gatt.readRemoteRssi();
        String rssi = next("last rssi", 30);
        say("rssi", "0 -50".equals(rssi) || "0 -51".equals(rssi) ? "known" : rssi);
        final BluetoothSocket socket = adapter.getRemoteDevice(ECHO).createInsecureRfcommSocketToServiceRecord(BACK);
        socket.connect();
        final String[] ended = new String[1];
        Thread reader = new Thread("reads") {
            @Override public void run() {
                try {
                    int value = socket.getInputStream().read();
                    ended[0] = "read " + value;
                } catch (IOException e) {
                    ended[0] = e.getMessage();
                }
            }
        };
        reader.start();
        say("again", 1);
        File finish = new File(getFilesDir(), "finish"), hostile = new File(getFilesDir(), "hostile");
        for (int i = 0; i < 240 && !finish.exists() && !hostile.exists() && client.lost == null; i++) {
            SystemClock.sleep(250);
        }
        if (finish.exists()) {
            say("still", client.notified > 0 && open.results > 0 ? "open" : "closed");
            socket.getOutputStream().write(7);
            reader.join(30_000);
            say("socket_still", ended[0]);
            socket.close();
            adapter.getBluetoothLeScanner().stopScan(open);
            gatt.close();
            return;
        }
        if (hostile.exists()) {
            say("sent", hostile());
        }
        for (int i = 0; i < 100 && client.lost == null; i++) {
            SystemClock.sleep(100);
        }
        say("lost", client.lost);
        reader.join(30_000);
        say("socket_lost", ended[0]);
        socket.close();
        SystemClock.sleep(1000);
        int before = client.notified + open.results;
        SystemClock.sleep(1500);
        say("after_that", client.notified + open.results == before ? "quiet" : "more came");
        say("scan_ended", open.error != 0 ? "failed" : "open");
        if (!legacy && !hostile.exists()) {
            say("after", refused());
        }
        BluetoothGatt more = null;
        if (hostile.exists()) {
            more = device.connectGatt(this, false, new Client("more"), BluetoothDevice.TRANSPORT_LE);
            String state = more == null ? "null" : next("more state", 45);
            say("more", state == null ? "no answer" : state.endsWith(" 2") ? "connected" : "failed");
            say("then", adapter.isEnabled());
            String socketState = "failed";
            try {
                BluetoothSocket another = adapter.getRemoteDevice(ECHO).createInsecureRfcommSocketToServiceRecord(BACK);
                socketState = connect(another).equals("connected") ? "connected" : "failed";
            } catch (IOException e) {
                // Android makes none while Bluetooth is off.
            }
            say("more_sockets", socketState);
        }
        gatt.close();
        if (more != null) {
            more.close();
        }
    }

    /**
     * What an app that does not keep to the wire could send, through the host's
     * own native (which checks the head of a frame; engine/tests/bluetooth_tests.cpp
     * has the ones it would not pass on). All but the last are well formed and about
     * nothing that exists.
     */
    private static String hostile() throws Exception {
        Method send = Class.forName("com.androdos.host.HostBluetoothSource").getDeclaredMethod("send", byte[].class);
        send.setAccessible(true);
        byte[][] frames = {
            frame(18, 0x7FFFFFFF, new byte[0]),                                      // discover, of no connection
            frame(19, 0x7FFFFFFF, new byte[] {-1, -1, 0, 0}),                         // read, of no connection
            frame(33, 0x7FFFFFFF, new byte[] {1}),                                    // write, to no socket
            frame(34, 0x7FFFFFFF, new byte[] {1, 0, 0, 0}),                           // room for more, in no socket
            frame(5, 0, new byte[] {-1, -1, -1, -1, -1, -1, -1, -1, 9})};             // pair with an address there cannot be
        StringBuilder sent = new StringBuilder();
        for (byte[] frame : frames) {
            sent.append((Boolean) send.invoke(null, (Object) frame) ? "1" : "0");
        }
        return sent.toString();
    }

    private static byte[] frame(int verb, int id, byte[] payload) {
        return ByteBuffer.allocate(16 + payload.length).order(ByteOrder.LITTLE_ENDIAN).putInt(0x31544241).putInt(verb).putInt(id).putInt(payload.length)
                .put(payload).array();
    }
}
