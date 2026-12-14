// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.location.Criteria;
import android.location.ILocationManager;
import android.os.Binder;
import android.os.IBinder;

import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code ILocationManager} ({@code location}): with it
 * {@code getSystemService(LOCATION_SERVICE)} is a LocationManager (Organic
 * Maps' application stopped at start without one, "Can't get
 * LOCATION_SERVICE", matrix run 49305481314). The host has no location
 * source: it answers as LocationManagerService does on a device with no
 * location provider and location turned off: no providers (none enabled,
 * none best), no last location, location disabled. Requests for updates are
 * accepted and never deliver a location (the defaults of ILocationManager).
 */
final class HostLocationManager extends ILocationManager.Default {
    static final String DESCRIPTOR = "android.location.ILocationManager";
    static final String SERVICE = "location";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostLocationManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public List<String> getAllProviders() {
        return new ArrayList<>();
    }

    @Override
    public List<String> getProviders(Criteria criteria, boolean enabledOnly) {
        return new ArrayList<>();
    }

    @Override
    public boolean hasProvider(String provider) {
        return false;
    }

    @Override
    public boolean isProviderEnabledForUser(String provider, int userId) {
        return false;
    }

    @Override
    public boolean isLocationEnabledForUser(int userId) {
        return false;
    }
}
