// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;

import java.util.HashSet;
import java.util.HashMap;
import java.util.Map;
import java.util.Set;

/**
 * Whether the Windows user lets this app use the PC's microphone, location,
 * camera or Bluetooth (art/framework/DEVICE-ACCESS.md). The engine keeps the answer and
 * asks the question in its own dialog (engine/src/device_access.cpp); what is
 * answered here only decides what the app is told. Each device's broker in
 * the engine checks the decision itself before it opens the device.
 */
final class HostDeviceAccess {
    static final String MICROPHONE = "microphone";
    static final String LOCATION = "location";
    static final String CAMERA = "camera";
    static final String BLUETOOTH = "bluetooth";

    static final String ALLOWED = "allowed";
    static final String DENIED = "denied";
    static final String UNASKED = "unasked";
    static final String FAILED = "failed";

    /** Apps check their permissions in bursts; a change by the user is seen this much later at most. */
    private static final long FRESH_NANOS = 250_000_000L;

    private static final class Known {
        final String answer;
        final long at;

        Known(String answer) {
            this.answer = answer;
            this.at = System.nanoTime();
        }
    }

    private static final Map<String, Known> known = new HashMap<>();
    private static final Set<String> asked = new HashSet<>();

    private HostDeviceAccess() {}

    /** The device a permission is about, or null. */
    static String device(String permission) {
        if (permission == null) {
            return null;
        }
        switch (permission) {
            case Manifest.permission.RECORD_AUDIO: return MICROPHONE;
            case Manifest.permission.ACCESS_FINE_LOCATION:
            case Manifest.permission.ACCESS_COARSE_LOCATION: return LOCATION;
            case Manifest.permission.CAMERA: return CAMERA;
            case Manifest.permission.BLUETOOTH_SCAN:
            case Manifest.permission.BLUETOOTH_CONNECT:
            case Manifest.permission.BLUETOOTH_ADVERTISE: return BLUETOOTH;
            default: return null;
        }
    }

    private static String keep(String device, String answer) {
        synchronized (known) {
            known.put(device, new Known(answer));
        }
        return answer;
    }

    /**
     * The user's decision now: ALLOWED, DENIED, UNASKED, or FAILED without the
     * engine. Never waits for the user: while a question or a Save dialog
     * occupies the engine, the last answer holds. About Bluetooth nobody is
     * asked on a PC that has none.
     */
    static String check(String device) {
        Known last;
        synchronized (known) {
            last = known.get(device);
        }
        if (last != null && System.nanoTime() - last.at < FRESH_NANOS) {
            return last.answer;
        }
        String answer = HostDesktop.available() ? HostDesktop.askNow("device " + device + " check") : FAILED;
        if (answer == null) {
            return last == null ? UNASKED : last.answer;
        }
        if (UNASKED.equals(answer) && BLUETOOTH.equals(device) && HostBluetooth.absent()) {
            answer = DENIED;
        }
        return keep(device, answer);
    }

    /**
     * The decision, after asking the user when there is none yet: ALLOWED,
     * DENIED or FAILED. Waits for the user (never on the main thread).
     */
    static String ask(String device) {
        if (!HostDesktop.available()) {
            return FAILED;
        }
        if (BLUETOOTH.equals(device) && !HostBluetooth.present()) {
            return DENIED;
        }
        String answer = HostDesktop.ask("device " + device + " ask");
        synchronized (known) {
            asked.add(device);
            known.remove(device);  // a question closed without an answer leaves the decision open
        }
        if (ALLOWED.equals(answer)) {
            keep(device, answer);
        }
        return answer;
    }

    /**
     * For a device's host service when the app starts using it: whether it may.
     * An app for API 22 or older cannot ask, so the user is asked here (never on
     * the main thread); {@code permission} is the one the use needs.
     */
    static boolean use(String permission, int uid) {
        String device = device(permission);
        if (device == null || !HostPermissions.holds(permission, uid)) {
            return false;
        }
        String answer = check(device);
        if (UNASKED.equals(answer) && HostPermissions.beforeRuntimePermissions()) {
            answer = ask(device);
        }
        return ALLOWED.equals(answer);
    }

    /** Whether the app asked in this run and the user closed the question without deciding. */
    static boolean undecided(String device) {
        synchronized (known) {
            if (!asked.contains(device)) {
                return false;
            }
        }
        return UNASKED.equals(check(device));
    }
}
