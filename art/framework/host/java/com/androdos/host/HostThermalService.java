// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.CoolingDevice;
import android.os.IBinder;
import android.os.IThermalEventListener;
import android.os.IThermalHeadroomListener;
import android.os.IThermalService;
import android.os.IThermalStatusListener;
import android.os.PowerManager;
import android.os.RemoteException;
import android.os.Temperature;

import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code IThermalService} ({@code thermalservice}), which
 * {@link PowerManager} needs: SystemServiceRegistry builds a PowerManager only
 * when both {@code power} and {@code thermalservice} are published (without it
 * {@code getSystemService(POWER_SERVICE)} is null: Conversations and K-9 Mail
 * failed at start, matrix run 49181225572). The host reads no thermal sensors,
 * so it answers as ThermalManagerService does on a device whose thermal HAL
 * reports nothing: status NONE, no temperatures or cooling devices, headroom
 * NaN (unsupported). Listeners are kept, a status listener hears the current
 * status once when it registers, and nothing ever changes.
 */
final class HostThermalService extends IThermalService.Default {
    static final String DESCRIPTOR = "android.os.IThermalService";
    static final String SERVICE = "thermalservice";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final List<IBinder> eventListeners = new ArrayList<>();
    private final List<IBinder> statusListeners = new ArrayList<>();
    private final List<IBinder> headroomListeners = new ArrayList<>();

    HostThermalService() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static boolean add(List<IBinder> listeners, IBinder listener) {
        if (listener == null) {
            throw new IllegalArgumentException("listener must not be null");
        }
        synchronized (listeners) {
            if (listeners.contains(listener)) {
                return false;
            }
            listeners.add(listener);
            return true;
        }
    }

    private static boolean remove(List<IBinder> listeners, IBinder listener) {
        synchronized (listeners) {
            return listener != null && listeners.remove(listener);
        }
    }

    @Override
    public boolean registerThermalEventListener(IThermalEventListener listener) {
        return add(eventListeners, listener == null ? null : listener.asBinder());
    }

    @Override
    public boolean registerThermalEventListenerWithType(IThermalEventListener listener, int type) {
        return add(eventListeners, listener == null ? null : listener.asBinder());
    }

    @Override
    public boolean unregisterThermalEventListener(IThermalEventListener listener) {
        return remove(eventListeners, listener == null ? null : listener.asBinder());
    }

    @Override
    public Temperature[] getCurrentTemperatures() {
        return new Temperature[0];
    }

    @Override
    public Temperature[] getCurrentTemperaturesWithType(int type) {
        return new Temperature[0];
    }

    @Override
    public boolean registerThermalStatusListener(IThermalStatusListener listener) throws RemoteException {
        boolean added = add(statusListeners, listener == null ? null : listener.asBinder());
        if (added) {
            listener.onStatusChange(PowerManager.THERMAL_STATUS_NONE);
        }
        HostLog.record("thermal.registerThermalStatusListener " + added);
        return added;
    }

    @Override
    public boolean unregisterThermalStatusListener(IThermalStatusListener listener) {
        return remove(statusListeners, listener == null ? null : listener.asBinder());
    }

    @Override
    public int getCurrentThermalStatus() {
        return PowerManager.THERMAL_STATUS_NONE;
    }

    @Override
    public CoolingDevice[] getCurrentCoolingDevices() {
        return new CoolingDevice[0];
    }

    @Override
    public CoolingDevice[] getCurrentCoolingDevicesWithType(int type) {
        return new CoolingDevice[0];
    }

    @Override
    public float getThermalHeadroom(int forecastSeconds) {
        return Float.NaN;
    }

    @Override
    public float[] getThermalHeadroomThresholds() {
        float[] thresholds = new float[PowerManager.THERMAL_STATUS_SHUTDOWN + 1];
        java.util.Arrays.fill(thresholds, Float.NaN);
        return thresholds;
    }

    @Override
    public boolean registerThermalHeadroomListener(IThermalHeadroomListener listener) {
        return add(headroomListeners, listener == null ? null : listener.asBinder());
    }

    @Override
    public boolean unregisterThermalHeadroomListener(IThermalHeadroomListener listener) {
        return remove(headroomListeners, listener == null ? null : listener.asBinder());
    }
}
