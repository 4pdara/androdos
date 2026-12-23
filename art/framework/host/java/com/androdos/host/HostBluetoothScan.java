// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityThread;
import android.app.PendingIntent;
import android.bluetooth.IBluetoothScan;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.IScannerCallback;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanRecord;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.AttributionSource;
import android.content.Intent;
import android.os.Binder;
import android.os.Handler;
import android.os.IBinder;
import android.os.ParcelUuid;
import android.os.RemoteException;
import android.os.SystemClock;
import android.os.WorkSource;

import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Host side of {@code IBluetoothScan} (art/framework/BLUETOOTH-HOST.md), after
 * Android 16's ScanController and ScanManager. The engine has one scan, open
 * while the app has a scanner; which scanner gets what, and when, is decided
 * here with the original {@link ScanFilter#matches}.
 *
 * <p>An advertisement and the answer to a scan request arrive as two events and
 * reach the app as one result, as from a phone's Bluetooth chip.
 */
final class HostBluetoothScan extends IBluetoothScan.Default {
    static final String DESCRIPTOR = "android.bluetooth.IBluetoothScan";
    /** How long an advertisement waits for the device's scan response the first time. */
    private static final long RESPONSE_WAIT_MS = 500;
    /** A device not heard for this long is lost (CALLBACK_TYPE_MATCH_LOST). */
    private static final long LOST_MS = 10_000;
    private static final int LEGACY_LENGTH = 62;
    private static final int MOST_DEVICES = 512;
    private static final int MOST_BATCH = 1000;

    /** A scanner of the app: a callback, or a PendingIntent. */
    private static final class Scanner {
        final int id;
        final IScannerCallback callback;
        final PendingIntent intent;
        ScanSettings settings;
        List<ScanFilter> filters;
        boolean started;
        final Map<Long, ScanResult> matched = new HashMap<>();
        final List<ScanResult> batch = new ArrayList<>();
        Runnable flush;

        Scanner(int id, IScannerCallback callback, PendingIntent intent) {
            this.id = id;
            this.callback = callback;
            this.intent = intent;
        }
    }

    /** What a device last sent. */
    private static final class Heard {
        int type;
        int flags;
        int rssi;
        int txPower;
        byte[] data;      // of its advertisement; null before the first
        byte[] response;  // to the scan request; null when none came
        long since;       // when it was first heard, elapsed realtime, ms
        long at;          // ns
        boolean waits;    // for the response, the first time
        boolean told;
    }

    private final Binder binder = new Binder(DESCRIPTOR);
    private final HostBluetooth bluetooth;
    private Handler worker;

    // The worker's only, but for ids.
    private final Map<Integer, Scanner> scanners = new LinkedHashMap<>();
    private final LinkedHashMap<Long, Heard> heard = new LinkedHashMap<>(64, 0.75f, true);
    private boolean open;
    private boolean openExtended;
    private int results;
    private int ids;

    HostBluetoothScan(HostBluetooth bluetooth) {
        this.bluetooth = bluetooth;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private synchronized Handler worker() {
        if (worker == null) {
            worker = HostBluetooth.handler("AndroDos Bluetooth scan");
        }
        return worker;
    }

    private synchronized int id() {
        return ++ids;
    }

    // ---- IBluetoothScan.

    @Override
    public void registerScanner(final IScannerCallback callback, WorkSource workSource, AttributionSource source) {
        HostBluetooth.needScan();
        final Scanner scanner = new Scanner(id(), callback, null);
        worker().post(new Runnable() {
            @Override public void run() {
                scanners.put(scanner.id, scanner);
                try {
                    callback.onScannerRegistered(0, scanner.id);
                } catch (RemoteException e) {
                    HostLog.record("bluetooth.scan " + e);
                }
            }
        });
    }

    @Override
    public void unregisterScanner(int id, AttributionSource source) {
        HostBluetooth.needScan();
        remove(id);
    }

    @Override
    public void startScan(final int id, final ScanSettings settings, final List<ScanFilter> filters, AttributionSource source) {
        HostBluetooth.needScan();
        worker().post(new Runnable() {
            @Override public void run() {
                start(scanners.get(id), settings, filters);
            }
        });
    }

    @Override
    public void stopScan(int id, AttributionSource source) {
        HostBluetooth.needScan();
        remove(id);
    }

    @Override
    public void startScanForIntent(final PendingIntent intent, final ScanSettings settings, final List<ScanFilter> filters, AttributionSource source) {
        HostBluetooth.needScan();
        final Scanner scanner = new Scanner(id(), null, intent);
        worker().post(new Runnable() {
            @Override public void run() {
                drop(intent);
                scanners.put(scanner.id, scanner);
                start(scanner, settings, filters);
            }
        });
    }

    @Override
    public void stopScanForIntent(final PendingIntent intent, AttributionSource source) {
        HostBluetooth.needScan();
        worker().post(new Runnable() {
            @Override public void run() {
                drop(intent);
                demand();
            }
        });
    }

    @Override
    public void flushPendingBatchResults(final int id, AttributionSource source) {
        HostBluetooth.needScan();
        worker().post(new Runnable() {
            @Override public void run() {
                Scanner scanner = scanners.get(id);
                if (scanner != null) {
                    flush(scanner);
                }
            }
        });
    }

    @Override
    public int numHwTrackFiltersAvailable(AttributionSource source) {
        HostBluetooth.needScan();
        return 16;
    }

    // ---- The worker: scanners.

    private void remove(final int id) {
        worker().post(new Runnable() {
            @Override public void run() {
                drop(scanners.remove(id));
                demand();
            }
        });
    }

    private void drop(PendingIntent intent) {
        for (Iterator<Scanner> all = scanners.values().iterator(); all.hasNext();) {
            Scanner scanner = all.next();
            if (intent.equals(scanner.intent)) {
                all.remove();
                drop(scanner);
            }
        }
    }

    private void drop(Scanner scanner) {
        if (scanner != null && scanner.flush != null) {
            worker().removeCallbacks(scanner.flush);
        }
    }

    private void start(final Scanner scanner, ScanSettings settings, List<ScanFilter> filters) {
        if (scanner == null) {
            return;
        }
        if (!bluetooth.allowed()) {
            HostLog.record("bluetooth.scan not allowed");
            fail(scanner);
            return;
        }
        scanner.settings = settings;
        scanner.filters = filters == null ? new ArrayList<ScanFilter>() : new ArrayList<>(filters);
        scanner.started = true;
        HostLog.record("bluetooth.scan start filters=" + scanner.filters.size() + " callbackType=" + settings.getCallbackType() + " delay="
                + settings.getReportDelayMillis() + " mayFind=" + bluetooth.mayFind());
        if (settings.getReportDelayMillis() > 0) {
            scanner.flush = new Runnable() {
                @Override public void run() {
                    flush(scanner);
                    worker().postDelayed(this, scanner.settings.getReportDelayMillis());
                }
            };
            worker().postDelayed(scanner.flush, settings.getReportDelayMillis());
        }
        demand();
        if ((settings.getCallbackType() & ScanSettings.CALLBACK_TYPE_MATCH_LOST) != 0) {
            worker().removeCallbacks(lost);
            worker().postDelayed(lost, 1000);
        }
    }

    /** Opens, widens or closes the engine's scan to what the scanners need now. */
    private void demand() {
        boolean wanted = false;
        boolean extended = false;
        for (Scanner scanner : scanners.values()) {
            if (scanner.started) {
                wanted = true;
                extended |= !scanner.settings.getLegacy();
            }
        }
        if (wanted && (!open || extended != openExtended)) {
            open = HostBluetoothSource.scan(true, extended);
            openExtended = extended;
        } else if (!wanted && open) {
            open = false;
            HostBluetoothSource.send(HostBluetoothSource.STOP_SCAN, 0);
            heard.clear();
            HostLog.record("bluetooth.scan stop results=" + results);
        }
    }

    private void fail(Scanner scanner) {
        scanners.remove(scanner.id);
        drop(scanner);
        if (scanner.callback == null) {
            send(scanner, new Intent().putExtra(BluetoothLeScanner.EXTRA_ERROR_CODE, ScanCallback.SCAN_FAILED_INTERNAL_ERROR));
            return;
        }
        try {
            scanner.callback.onScanManagerErrorCallback(ScanCallback.SCAN_FAILED_INTERNAL_ERROR);
        } catch (RemoteException e) {
            HostLog.record("bluetooth.scan " + e);
        }
    }

    // ---- The engine's events (the reader's thread).

    void ended(final int reason) {
        worker().post(new Runnable() {
            @Override public void run() {
                if (reason != HostBluetoothSource.SCAN_REFUSED && reason != HostBluetoothSource.SCAN_FAILED) {
                    return;  // the host asked for it
                }
                HostLog.record("bluetooth.scan ended reason=" + reason);
                open = false;
                heard.clear();
                for (Scanner scanner : new ArrayList<>(scanners.values())) {
                    if (scanner.started) {
                        fail(scanner);
                    }
                }
            }
        });
    }

    void advert(ByteBuffer in) {
        final long at = SystemClock.elapsedRealtimeNanos();
        final long address = in.getLong();
        final int type = in.get();
        final int flags = in.get();
        final int rssi = in.get();
        final int txPower = in.get();
        final byte[] data = new byte[in.remaining()];
        in.get(data);
        worker().post(new Runnable() {
            @Override public void run() {
                found(address, type, flags, rssi, txPower, data, at);
            }
        });
    }

    // ---- The worker: results.

    private void found(final long address, int type, int flags, int rssi, int txPower, byte[] data, long at) {
        if (!open) {
            return;
        }
        Heard device = heard.get(address);
        if (device == null) {
            device = new Heard();
            device.since = SystemClock.elapsedRealtime();
            heard.put(address, device);
            for (Iterator<Heard> all = heard.values().iterator(); heard.size() > MOST_DEVICES && all.hasNext();) {
                all.next();
                all.remove();
            }
        }
        device.type = type;
        device.rssi = rssi;
        device.txPower = txPower;
        device.at = at;
        if ((flags & HostBluetoothSource.RESPONSE) != 0) {
            boolean changed = !Arrays.equals(device.response, data);
            device.response = data;
            if (device.data != null && (changed || !device.told)) {
                report(address, device);
            }
            return;
        }
        device.flags = flags;
        device.data = data;
        boolean answers = (flags & HostBluetoothSource.SCANNABLE) != 0 && (flags & HostBluetoothSource.LONG) == 0;
        if (!answers || device.response != null || SystemClock.elapsedRealtime() - device.since >= RESPONSE_WAIT_MS) {
            report(address, device);
        } else if (!device.waits) {
            device.waits = true;
            final Heard waiting = device;
            worker().postDelayed(new Runnable() {
                @Override public void run() {
                    if (!waiting.told && heard.get(address) == waiting) {
                        report(address, waiting);  // it answers no scan request
                    }
                }
            }, RESPONSE_WAIT_MS);
        }
    }

    private void report(long address, Heard device) {
        device.told = true;
        boolean legacy = (device.flags & HostBluetoothSource.LONG) == 0;
        int length = device.data.length + (device.response == null ? 0 : device.response.length);
        // Legacy ones have a fixed length on a phone, zeros after what was sent.
        byte[] bytes = Arrays.copyOf(device.data, legacy ? Math.max(length, LEGACY_LENGTH) : length);
        if (device.response != null) {
            System.arraycopy(device.response, 0, bytes, device.data.length, device.response.length);
        }
        ScanRecord record = ScanRecord.parseFromBytes(bytes);
        bluetooth.heard(address, device.type, device.rssi, record == null ? null : record.getDeviceName());
        if (scanners.isEmpty() || !bluetooth.mayFind() || bluetooth.notForLocation() && beacon(record)) {
            return;
        }
        int event = (legacy ? 0x10 : 0) | ((device.flags & HostBluetoothSource.CONNECTABLE) != 0 ? 1 : 0);
        ScanResult result = new ScanResult(bluetooth.device(address), event, 1, 0, ScanResult.SID_NOT_PRESENT, device.txPower, device.rssi,
                ScanResult.PERIODIC_INTERVAL_NOT_PRESENT, record, device.at);
        for (Scanner scanner : new ArrayList<>(scanners.values())) {
            if (scanner.started && (legacy || !scanner.settings.getLegacy()) && matches(scanner, result)) {
                results++;
                deliver(scanner, address, result);
            }
        }
    }

    private static boolean matches(Scanner scanner, ScanResult result) {
        if (scanner.filters.isEmpty()) {
            return true;
        }
        for (ScanFilter filter : scanner.filters) {
            if (filter.matches(result)) {
                return true;
            }
        }
        return false;
    }

    /** A device whose place is known (iBeacon, Eddystone): not for an app that says it does not look for its own. */
    private static boolean beacon(ScanRecord record) {
        if (record == null) {
            return false;
        }
        byte[] apple = record.getManufacturerSpecificData(0x004C);
        return apple != null && apple.length > 0 && apple[0] == 2
                || record.getServiceData() != null && record.getServiceData().containsKey(ParcelUuid.fromString("0000feaa-0000-1000-8000-00805f9b34fb"));
    }

    private void deliver(Scanner scanner, long address, ScanResult result) {
        int kind = scanner.settings.getCallbackType();
        if ((kind & (ScanSettings.CALLBACK_TYPE_FIRST_MATCH | ScanSettings.CALLBACK_TYPE_MATCH_LOST)) != 0) {
            boolean first = scanner.matched.put(address, result) == null;
            if (first && (kind & ScanSettings.CALLBACK_TYPE_FIRST_MATCH) != 0) {
                foundOrLost(scanner, true, result);
            }
            return;
        }
        if (scanner.settings.getReportDelayMillis() > 0) {
            scanner.batch.add(result);
            if (scanner.batch.size() >= MOST_BATCH) {
                flush(scanner);
            }
            return;
        }
        if (scanner.callback == null) {
            sendResults(scanner, ScanSettings.CALLBACK_TYPE_ALL_MATCHES, java.util.Collections.singletonList(result));
            return;
        }
        try {
            scanner.callback.onScanResult(result);
        } catch (RemoteException e) {
            HostLog.record("bluetooth.scan " + e);
        }
    }

    private void foundOrLost(Scanner scanner, boolean found, ScanResult result) {
        if (scanner.callback == null) {
            sendResults(scanner, found ? ScanSettings.CALLBACK_TYPE_FIRST_MATCH : ScanSettings.CALLBACK_TYPE_MATCH_LOST,
                    java.util.Collections.singletonList(result));
            return;
        }
        try {
            scanner.callback.onFoundOrLost(found, result);
        } catch (RemoteException e) {
            HostLog.record("bluetooth.scan " + e);
        }
    }

    private void flush(Scanner scanner) {
        List<ScanResult> batch = new ArrayList<>(scanner.batch);
        scanner.batch.clear();
        if (scanner.callback == null) {
            if (!batch.isEmpty()) {
                sendResults(scanner, ScanSettings.CALLBACK_TYPE_ALL_MATCHES, batch);
            }
            return;
        }
        try {
            scanner.callback.onBatchScanResults(batch);
        } catch (RemoteException e) {
            HostLog.record("bluetooth.scan " + e);
        }
    }

    private void sendResults(Scanner scanner, int kind, List<ScanResult> found) {
        send(scanner, new Intent().putExtra(BluetoothLeScanner.EXTRA_CALLBACK_TYPE, kind)
                .putParcelableArrayListExtra(BluetoothLeScanner.EXTRA_LIST_SCAN_RESULT, new ArrayList<>(found)));
    }

    private void send(Scanner scanner, Intent intent) {
        try {
            scanner.intent.send(ActivityThread.currentApplication(), 0, intent);
        } catch (PendingIntent.CanceledException e) {
            scanners.remove(scanner.id);  // the app took it back
            drop(scanner);
            demand();
        }
    }

    private final Runnable lost = new Runnable() {
        @Override public void run() {
            boolean wanted = false;
            long now = SystemClock.elapsedRealtimeNanos();
            for (Scanner scanner : new ArrayList<>(scanners.values())) {
                if (!scanner.started || (scanner.settings.getCallbackType() & ScanSettings.CALLBACK_TYPE_MATCH_LOST) == 0) {
                    continue;
                }
                wanted = true;
                for (Iterator<ScanResult> all = scanner.matched.values().iterator(); all.hasNext();) {
                    ScanResult result = all.next();
                    if (now - result.getTimestampNanos() > LOST_MS * 1_000_000) {
                        all.remove();
                        foundOrLost(scanner, false, result);
                    }
                }
            }
            if (wanted) {
                worker().postDelayed(this, 1000);
            }
        }
    };
}
