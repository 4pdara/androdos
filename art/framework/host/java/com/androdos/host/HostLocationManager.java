// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.app.ActivityThread;
import android.app.PendingIntent;
import android.content.Intent;
import android.location.Criteria;
import android.location.Geofence;
import android.location.GnssCapabilities;
import android.location.ILocationCallback;
import android.location.ILocationListener;
import android.location.ILocationManager;
import android.location.LastLocationRequest;
import android.location.Location;
import android.location.LocationManager;
import android.location.LocationProvider;
import android.location.LocationRequest;
import android.location.provider.ForwardGeocodeRequest;
import android.location.provider.IGeocodeCallback;
import android.location.provider.IProviderRequestListener;
import android.location.provider.ProviderProperties;
import android.location.provider.ReverseGeocodeRequest;
import android.os.Binder;
import android.os.Build;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.ICancellationSignal;
import android.os.RemoteException;
import android.os.SystemClock;

import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.Executor;

/**
 * Host side of {@code ILocationManager} ({@code location}) over the PC's
 * location (art/framework/LOCATION-HOST.md), after Android 16's
 * LocationManagerService and LocationProviderManager. The engine opens
 * Windows' location outside the AppContainer while the app listens and the
 * user allows it ({@link HostLocationSource}); all providers have that one
 * source, and a position says itself how exact it is. An app that holds only
 * ACCESS_COARSE_LOCATION gets {@link HostLocationFudger}'s positions; one that
 * holds neither gets the SecurityException it gets on a device.
 *
 * <p>No satellites: their status, NMEA and measurements are accepted and never
 * come, as on a device without GNSS. No geocoder, no geofences, and no mock
 * providers.
 *
 * <p>Runs without the engine's broker (the fixture's probes) answer as a
 * device with no provider and location turned off: Organic Maps' application
 * stopped at start without this service (matrix run 49305481314).
 *
 * <p>No position is recorded or printed, only names, intervals and states.
 */
final class HostLocationManager extends ILocationManager.Default {
    static final String DESCRIPTOR = "android.location.ILocationManager";
    static final String SERVICE = "location";

    private static final int NONE = 0;
    private static final int COARSE = 1;
    private static final int FINE = 2;

    // LocationProviderManager's limits.
    private static final long MIN_COARSE_INTERVAL_MS = 10 * 60 * 1000;
    private static final long MAX_CURRENT_LOCATION_AGE_MS = 30 * 1000;
    private static final long MAX_GET_CURRENT_LOCATION_TIMEOUT_MS = 30 * 1000;
    private static final long MAX_FASTEST_INTERVAL_JITTER_MS = 30 * 1000;

    /** How long an answer about Windows' switch holds, and how often it is asked while the app waits for it to be turned on. */
    private static final long STATE_FRESH_MS = 2000;
    private static final long STATE_POLL_MS = 5000;

    /** In LocationManagerService's order. */
    private static final List<String> PROVIDERS = Collections.unmodifiableList(Arrays.asList(LocationManager.PASSIVE_PROVIDER,
            LocationManager.NETWORK_PROVIDER, LocationManager.FUSED_PROVIDER, LocationManager.GPS_PROVIDER));

    /** The service of this process, for the settings provider. */
    private static volatile HostLocationManager instance;

    private final Binder binder = new Binder(DESCRIPTOR);
    private final Object lock = new Object();
    private final HostLocationFudger fudger = new HostLocationFudger(new SecureRandom());

    // Guarded by lock.
    private final List<Registration> registrations = new ArrayList<>();
    private Handler worker;
    private int state;  // HostLocationSource.ON, OFF or UNAVAILABLE; 0 until the engine said
    private long stateAsked = -STATE_FRESH_MS;
    private Location lastFine;
    private Location lastCoarse;

    // The worker's only.
    private boolean open;
    private long openInterval;
    private boolean openPrecise;

    /** One request of the app: a listener, a pending intent or getCurrentLocation. */
    private static final class Registration {
        final String provider;
        final LocationRequest request;
        final Object key;  // the listener's or callback's binder, or the PendingIntent
        final int uid;
        final long expires;  // elapsed realtime, ms
        ILocationListener listener;
        ILocationCallback callback;
        PendingIntent intent;
        PendingIntent.CancelListener canceled;
        boolean removed;
        Location delivered;
        int count;

        Registration(String provider, LocationRequest request, Object key, int uid) {
            this.provider = provider;
            this.request = request;
            this.key = key;
            this.uid = uid;
            this.expires = request.getExpirationRealtimeMs(SystemClock.elapsedRealtime());
        }

        boolean passive() {
            return LocationManager.PASSIVE_PROVIDER.equals(provider) || request.getIntervalMillis() == LocationRequest.PASSIVE_INTERVAL;
        }
    }

    HostLocationManager() {
        binder.attachInterface(this, DESCRIPTOR);
        instance = this;
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    // ---- Permissions.

    private static int level(int uid) {
        return HostPermissions.holds(Manifest.permission.ACCESS_FINE_LOCATION, uid) ? FINE
                : HostPermissions.holds(Manifest.permission.ACCESS_COARSE_LOCATION, uid) ? COARSE : NONE;
    }

    private static int enforceLevel() {
        int uid = android.os.Process.myUid();
        int level = level(uid);
        if (level == NONE) {
            throw new SecurityException("uid " + uid + " does not have " + Manifest.permission.ACCESS_COARSE_LOCATION + " or "
                    + Manifest.permission.ACCESS_FINE_LOCATION + ".");
        }
        return level;
    }

    private static SecurityException lacks(String permission) {
        return new SecurityException("uid " + android.os.Process.myUid() + " does not have " + permission + ".");
    }

    // ---- The engine.

    /** The thread that delivers and that talks to the engine, and the one that reads its records. */
    private Handler worker() {
        synchronized (lock) {
            if (worker == null) {
                HandlerThread thread = new HandlerThread("AndroDos location");
                thread.setDaemon(true);
                thread.start();
                worker = new Handler(thread.getLooper());
                Thread reader = new Thread(new Runnable() {
                    @Override public void run() {
                        read();
                    }
                }, "AndroDos location reader");
                reader.setDaemon(true);
                reader.start();
            }
            return worker;
        }
    }

    private void read() {
        long[] numbers = new long[4];
        double[] values = new double[7];
        for (int kind; (kind = HostLocationSource.receive(numbers, values)) != 0;) {
            if (kind == HostLocationSource.STATE) {
                stateChanged((int) numbers[0]);
            } else {
                final Location fix = location(numbers, values);
                worker().post(new Runnable() {
                    @Override public void run() {
                        fixed(fix);
                    }
                });
            }
        }
        HostLog.record("location.source ended");
    }

    private static Location location(long[] numbers, double[] values) {
        // The position a passive listener sees names the provider it came from.
        Location fix = new Location(numbers[0] == HostLocationSource.SATELLITE ? LocationManager.GPS_PROVIDER : LocationManager.NETWORK_PROVIDER);
        long fields = numbers[1];
        fix.setTime(numbers[2]);
        fix.setElapsedRealtimeNanos(Math.max(1, SystemClock.elapsedRealtimeNanos() - numbers[3] * 1_000_000));
        fix.setLatitude(values[0]);
        fix.setLongitude(values[1]);
        fix.setAccuracy((float) values[2]);
        boolean accurate = (fields & HostLocationSource.ALTITUDE_ACCURACY) != 0;
        if ((fields & HostLocationSource.ALTITUDE) != 0) {
            fix.setAltitude(values[3]);
            if (accurate) {
                fix.setVerticalAccuracyMeters((float) values[4]);
            }
        }
        if ((fields & HostLocationSource.SEA_LEVEL_ALTITUDE) != 0) {
            fix.setMslAltitudeMeters(values[3]);
            if (accurate) {
                fix.setMslAltitudeAccuracyMeters((float) values[4]);
            }
        }
        if ((fields & HostLocationSource.SPEED) != 0) {
            fix.setSpeed((float) values[5]);
        }
        if ((fields & HostLocationSource.BEARING) != 0) {
            fix.setBearing((float) values[6]);
        }
        return fix;
    }

    /** Whether location is on for the PC and for desktop programs; assumed until Windows said otherwise. */
    private boolean enabled() {
        if (!HostLocationSource.available()) {
            return false;
        }
        worker();
        synchronized (lock) {
            long now = SystemClock.elapsedRealtime();
            if (now - stateAsked >= STATE_FRESH_MS) {
                stateAsked = now;
                HostLocationSource.send(HostLocationSource.QUERY, 0, false);
            }
            // The first answer is waited for; later ones come as a change.
            for (long end = now + 1000; state == 0 && now < end; now = SystemClock.elapsedRealtime()) {
                try {
                    lock.wait(end - now);
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    break;
                }
            }
            return state == 0 || state == HostLocationSource.ON;
        }
    }

    /** Settings.Secure.LOCATION_MODE, which older apps read: high accuracy or off. */
    static String mode() {
        HostLocationManager service = instance;
        return service != null && service.enabled() ? "3" : "0";
    }

    private void stateChanged(int now) {
        final boolean refused = now == HostLocationSource.REFUSED;
        final Boolean changed;
        synchronized (lock) {
            int before = state;
            if (!refused) {
                state = now;
            }
            boolean was = before == 0 || before == HostLocationSource.ON;
            boolean is = state == 0 || state == HostLocationSource.ON;
            changed = before == 0 || was == is ? null : Boolean.valueOf(is);
            if (!is) {
                lastFine = null;
                lastCoarse = null;
            }
            lock.notifyAll();
        }
        if (!refused && changed == null) {
            return;
        }
        worker().post(new Runnable() {
            @Override public void run() {
                if (refused) {
                    // The user took the permission back: the next request asks the engine again.
                    HostLog.record("location.source refused");
                    open = false;
                } else {
                    switched(changed);
                }
            }
        });
    }

    /** Worker: Windows' switch was turned. */
    private void switched(boolean enabled) {
        HostLog.record("location.enabled " + enabled);
        for (Registration r : registrations()) {
            if (r.callback != null) {
                if (!enabled) {
                    current(r, null);
                }
            } else {
                enabledChanged(r, enabled);
            }
        }
        send(new Intent(LocationManager.MODE_CHANGED_ACTION).putExtra(LocationManager.EXTRA_LOCATION_ENABLED, enabled));
        for (String provider : PROVIDERS) {
            if (!LocationManager.PASSIVE_PROVIDER.equals(provider)) {
                send(new Intent(LocationManager.PROVIDERS_CHANGED_ACTION).putExtra(LocationManager.EXTRA_PROVIDER_NAME, provider)
                        .putExtra(LocationManager.EXTRA_PROVIDER_ENABLED, enabled));
            }
        }
        demand(enabled);
    }

    private static void send(Intent intent) {
        intent.addFlags(Intent.FLAG_RECEIVER_REGISTERED_ONLY | Intent.FLAG_RECEIVER_FOREGROUND);
        HostBroadcasts.deliver(intent, null, null, null, 0, null, null);
    }

    // ---- What the app asks for.

    private List<Registration> registrations() {
        synchronized (lock) {
            return new ArrayList<>(registrations);
        }
    }

    private static void requireProvider(String provider) {
        if (!PROVIDERS.contains(provider)) {
            throw new IllegalArgumentException("provider \"" + provider + "\" does not exist");
        }
    }

    private void add(final Registration r) {
        HostLog.record("location.request " + r.provider + (r.callback != null ? " once" : r.intent != null ? " intent" : " listener") + " interval="
                + (r.passive() ? "passive" : Long.toString(r.request.getIntervalMillis())) + " level=" + (level(r.uid) == FINE ? "fine" : "coarse"));
        synchronized (lock) {
            for (int i = registrations.size() - 1; i >= 0; i--) {
                Registration other = registrations.get(i);
                if (other.provider.equals(r.provider) && other.key.equals(r.key)) {
                    r.delivered = other.delivered;  // the same listener again: a new request, the same history
                    remove(other);
                }
            }
            registrations.add(r);
        }
        worker().post(new Runnable() {
            @Override public void run() {
                started(r);
            }
        });
    }

    /** With the lock. */
    private void remove(Registration r) {
        r.removed = true;
        registrations.remove(r);
        if (r.canceled != null) {
            r.intent.removeCancelListener(r.canceled);
            r.canceled = null;
        }
    }

    private void end(Registration r) {
        synchronized (lock) {
            if (r.removed) {
                return;
            }
            remove(r);
        }
        demandLater();
    }

    private void demandLater() {
        worker().post(new Runnable() {
            @Override public void run() {
                demand(false);
            }
        });
    }

    /** Worker: a new request. */
    private void started(final Registration r) {
        boolean enabled = enabled();
        if (r.removed) {
            return;
        }
        long now = SystemClock.elapsedRealtime();
        if (r.expires <= now) {
            expired(r);
            return;
        }
        if (r.expires < Long.MAX_VALUE) {
            worker().postDelayed(new Runnable() {
                @Override public void run() {
                    expired(r);
                }
            }, r.expires - now);
        }
        if (!enabled) {
            // The app is told at once, as on a device.
            if (r.callback != null) {
                current(r, null);
                return;
            }
            enabledChanged(r, false);
        } else if (r.callback != null) {
            Location last = last(r.uid, r.provider, MAX_CURRENT_LOCATION_AGE_MS);
            if (last != null) {
                current(r, last);
                return;
            }
        } else if (HostActivityLauncher.applicationInfo().targetSdkVersion >= Build.VERSION_CODES.S
                && r.request.getIntervalMillis() > MAX_CURRENT_LOCATION_AGE_MS) {
            // A slow request starts with a position of before, when it is no older than the interval.
            Location last = last(r.uid, r.provider, r.request.getIntervalMillis());
            if (last != null) {
                offer(r, last);
            }
        }
        demand(!r.passive());
    }

    private void expired(Registration r) {
        if (r.callback != null) {
            current(r, null);
        } else {
            end(r);
        }
    }

    /**
     * Worker: opens, changes or closes the engine's source to what all requests
     * need together. {@code again}: also when it is open as needed, since a
     * newly opened source gives a position at once.
     */
    private void demand(boolean again) {
        long interval = Long.MAX_VALUE;
        boolean precise = false;
        int uid = 0;
        for (Registration r : registrations()) {
            int level = r.passive() ? NONE : level(r.uid);
            if (level == NONE) {
                continue;
            }
            uid = r.uid;
            interval = Math.min(interval, r.callback != null ? 0
                    : level == FINE ? r.request.getIntervalMillis() : Math.max(r.request.getIntervalMillis(), MIN_COARSE_INTERVAL_MS));
            precise |= level == FINE && (LocationManager.GPS_PROVIDER.equals(r.provider)
                    || r.request.getQuality() == LocationRequest.QUALITY_HIGH_ACCURACY);
        }
        if (interval == Long.MAX_VALUE) {
            if (open) {
                open = false;
                HostLocationSource.send(HostLocationSource.STOP, 0, false);
                HostLog.record("location.source closed");
            }
            return;
        }
        if (open && !again && interval == openInterval && precise == openPrecise) {
            return;
        }
        // An app for API 22 or older holds the permission before the user was asked: asked here.
        if (!HostDeviceAccess.use(precise ? Manifest.permission.ACCESS_FINE_LOCATION : Manifest.permission.ACCESS_COARSE_LOCATION, uid)
                && !HostDeviceAccess.use(Manifest.permission.ACCESS_FINE_LOCATION, uid)) {
            HostLog.record("location.source not allowed");
            return;
        }
        open = HostLocationSource.send(HostLocationSource.LISTEN, (int) Math.min(interval, Integer.MAX_VALUE), precise);
        openInterval = interval;
        openPrecise = precise;
        HostLog.record("location.source " + (open ? "open" : "unavailable") + " interval=" + interval + " precise=" + precise);
        watch();
    }

    private boolean watching;

    /** Worker: while the app listens and location is off, whether the user turned it on. */
    private void watch() {
        if (watching) {
            return;
        }
        watching = true;
        worker().postDelayed(new Runnable() {
            @Override public void run() {
                watching = false;
                if (open && !enabled()) {
                    watch();
                }
            }
        }, STATE_POLL_MS);
    }

    // ---- Delivery (worker).

    private void fixed(Location fix) {
        Location coarse = fudger.coarse(fix);
        synchronized (lock) {
            if (state != 0 && state != HostLocationSource.ON) {
                return;
            }
            lastFine = fix;
            // Kept for as long as a coarse app may not have a newer one (LastLocation).
            if (lastCoarse == null || coarse.getElapsedRealtimeMillis() - MIN_COARSE_INTERVAL_MS > lastCoarse.getElapsedRealtimeMillis()) {
                lastCoarse = coarse;
            }
        }
        for (Registration r : registrations()) {
            int level = level(r.uid);
            if (level == NONE) {
                continue;
            }
            Location position = named(level == FINE ? fix : coarse, r.provider);
            if (r.callback != null) {
                current(r, position);
            } else {
                offer(r, position);
            }
        }
    }

    /** The app's own copy, of the provider it asked. */
    private static Location named(Location position, String provider) {
        Location copy = new Location(position);
        if (!LocationManager.PASSIVE_PROVIDER.equals(provider)) {
            copy.setProvider(provider);
        }
        return copy;
    }

    private Location last(int uid, String provider, long maxAgeMs) {
        int level = level(uid);
        synchronized (lock) {
            Location last = level == FINE ? lastFine : level == COARSE ? lastCoarse : null;
            return last == null || last.getElapsedRealtimeAgeMillis() > maxAgeMs ? null : named(last, provider);
        }
    }

    /** The answer of getCurrentLocation: once, null when there is none. */
    private void current(Registration r, Location position) {
        synchronized (lock) {
            if (r.removed) {
                return;
            }
            remove(r);
        }
        try {
            r.callback.onLocation(position);
        } catch (RemoteException e) {
            HostLog.record("location.callback failed");
        }
        demandLater();
    }

    /** A position for a listener or pending intent, when the request takes it (acceptLocationChange). */
    private void offer(Registration r, Location position) {
        if (r.removed) {
            return;
        }
        if (SystemClock.elapsedRealtime() >= r.expires) {
            end(r);
            return;
        }
        if (r.delivered != null) {
            long interval = r.request.getIntervalMillis();
            long jitter = Math.min(interval / 10, MAX_FASTEST_INTERVAL_JITTER_MS);
            if (position.getElapsedRealtimeMillis() - r.delivered.getElapsedRealtimeMillis() < r.request.getMinUpdateIntervalMillis() - jitter) {
                return;
            }
            double distance = r.request.getMinUpdateDistanceMeters();
            if (distance > 0 && position.distanceTo(r.delivered) <= distance) {
                return;
            }
        }
        r.delivered = new Location(position);
        try {
            if (r.listener != null) {
                r.listener.onLocationChanged(new ArrayList<>(Collections.singletonList(position)), null);
            } else {
                r.intent.send(ActivityThread.currentApplication(), 0, new Intent().putExtra(LocationManager.KEY_LOCATION_CHANGED, position));
            }
        } catch (RemoteException | PendingIntent.CanceledException e) {
            end(r);
            return;
        }
        if (++r.count >= r.request.getMaxUpdates()) {
            end(r);
        }
    }

    private void enabledChanged(Registration r, boolean enabled) {
        try {
            if (r.listener != null) {
                r.listener.onProviderEnabledChanged(r.provider, enabled);
            } else {
                r.intent.send(ActivityThread.currentApplication(), 0, new Intent().putExtra(LocationManager.KEY_PROVIDER_ENABLED, enabled));
            }
        } catch (RemoteException | PendingIntent.CanceledException e) {
            end(r);
        }
    }

    // ---- ILocationManager: positions.

    @Override
    public Location getLastLocation(String provider, LastLocationRequest request, String packageName, String attributionTag) {
        enforceLevel();
        return PROVIDERS.contains(provider) ? last(android.os.Process.myUid(), provider, Long.MAX_VALUE) : null;
    }

    @Override
    public ICancellationSignal getCurrentLocation(String provider, LocationRequest request, ILocationCallback callback, String packageName,
            String attributionTag, String listenerId) throws RemoteException {
        enforceLevel();
        if (!HostLocationSource.available()) {
            callback.onLocation(null);
            return CancellationSignal.createTransport();
        }
        requireProvider(provider);
        if (request.getDurationMillis() > MAX_GET_CURRENT_LOCATION_TIMEOUT_MS) {
            request = new LocationRequest.Builder(request).setDurationMillis(MAX_GET_CURRENT_LOCATION_TIMEOUT_MS).build();
        }
        final Registration r = new Registration(provider, request, callback.asBinder(), android.os.Process.myUid());
        r.callback = callback;
        add(r);
        ICancellationSignal cancel = CancellationSignal.createTransport();
        CancellationSignal.fromTransport(cancel).setOnCancelListener(new CancellationSignal.OnCancelListener() {
            @Override public void onCancel() {
                end(r);
            }
        });
        return cancel;
    }

    @Override
    public void registerLocationListener(String provider, LocationRequest request, ILocationListener listener, String packageName,
            String attributionTag, String listenerId) {
        enforceLevel();
        if (!HostLocationSource.available()) {
            return;
        }
        requireProvider(provider);
        Registration r = new Registration(provider, request, listener.asBinder(), android.os.Process.myUid());
        r.listener = listener;
        add(r);
    }

    @Override
    public void unregisterLocationListener(ILocationListener listener) {
        unregister(listener.asBinder());
    }

    @Override
    public void registerLocationPendingIntent(String provider, LocationRequest request, PendingIntent intent, String packageName,
            String attributionTag) {
        enforceLevel();
        if (!HostLocationSource.available()) {
            return;
        }
        requireProvider(provider);
        final Registration r = new Registration(provider, request, intent, android.os.Process.myUid());
        r.intent = intent;
        PendingIntent.CancelListener canceled = new PendingIntent.CancelListener() {
            @Override public void onCanceled(PendingIntent which) {
                end(r);
            }
        };
        Executor direct = new Executor() {
            @Override public void execute(Runnable command) {
                command.run();
            }
        };
        if (!intent.addCancelListener(direct, canceled)) {
            return;  // already canceled
        }
        r.canceled = canceled;
        add(r);
    }

    @Override
    public void unregisterLocationPendingIntent(PendingIntent intent) {
        unregister(intent);
    }

    private void unregister(Object key) {
        boolean found = false;
        synchronized (lock) {
            for (int i = registrations.size() - 1; i >= 0; i--) {
                if (registrations.get(i).key.equals(key)) {
                    remove(registrations.get(i));
                    found = true;
                }
            }
        }
        if (found) {
            HostLog.record("location.remove");
            demandLater();
        }
    }

    private Registration registered(String provider, Object key) {
        requireProvider(provider);
        for (Registration r : registrations()) {
            if (r.provider.equals(provider) && r.key.equals(key)) {
                return r;
            }
        }
        return null;
    }

    /** Nothing is held back in batches, so a flush is complete at once. */
    @Override
    public void requestListenerFlush(String provider, ILocationListener listener, final int requestCode) {
        final Registration r = registered(provider, listener.asBinder());
        if (r == null) {
            throw new IllegalArgumentException("unregistered listener cannot be flushed");
        }
        worker().post(new Runnable() {
            @Override public void run() {
                try {
                    r.listener.onFlushComplete(requestCode);
                } catch (RemoteException e) {
                    end(r);
                }
            }
        });
    }

    @Override
    public void requestPendingIntentFlush(String provider, PendingIntent intent, final int requestCode) {
        final Registration r = registered(provider, intent);
        if (r == null) {
            throw new IllegalArgumentException("unregistered pending intent cannot be flushed");
        }
        worker().post(new Runnable() {
            @Override public void run() {
                try {
                    r.intent.send(ActivityThread.currentApplication(), 0, new Intent().putExtra(LocationManager.KEY_FLUSH_COMPLETE, requestCode));
                } catch (PendingIntent.CanceledException e) {
                    end(r);
                }
            }
        });
    }

    // ---- ILocationManager: providers.

    private static List<String> providers() {
        return HostLocationSource.available() ? PROVIDERS : Collections.<String>emptyList();
    }

    @Override
    public List<String> getAllProviders() {
        return new ArrayList<>(providers());
    }

    @Override
    public List<String> getProviders(Criteria criteria, boolean enabledOnly) {
        List<String> found = new ArrayList<>();
        if (level(android.os.Process.myUid()) == NONE || enabledOnly && !enabled()) {
            return found;
        }
        for (String provider : providers()) {
            if (criteria == null || LocationProvider.propertiesMeetCriteria(provider, properties(provider), criteria)) {
                found.add(provider);
            }
        }
        return found;
    }

    @Override
    public String getBestProvider(Criteria criteria, boolean enabledOnly) {
        List<String> found = getProviders(criteria, enabledOnly);
        if (found.isEmpty()) {
            found = getProviders(null, enabledOnly);
        }
        for (String provider : new String[] {LocationManager.FUSED_PROVIDER, LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER}) {
            if (found.contains(provider)) {
                return provider;
            }
        }
        return found.isEmpty() ? null : found.get(0);
    }

    @Override
    public boolean hasProvider(String provider) {
        return providers().contains(provider);
    }

    /**
     * What a PC gives: positions from Wi-Fi networks around it or its address,
     * which need the network, and rarely a receiver of its own. An altitude,
     * speed or bearing Windows has comes with the position but is not promised.
     */
    private static ProviderProperties properties(String provider) {
        ProviderProperties.Builder properties = new ProviderProperties.Builder().setPowerUsage(ProviderProperties.POWER_USAGE_LOW);
        if (LocationManager.PASSIVE_PROVIDER.equals(provider)) {
            return properties.setAccuracy(ProviderProperties.ACCURACY_COARSE).build();
        }
        return properties.setHasNetworkRequirement(true).setAccuracy(LocationManager.NETWORK_PROVIDER.equals(provider)
                ? ProviderProperties.ACCURACY_COARSE : ProviderProperties.ACCURACY_FINE).build();
    }

    @Override
    public ProviderProperties getProviderProperties(String provider) {
        if (!providers().contains(provider)) {
            throw new IllegalArgumentException("provider \"" + provider + "\" does not exist");
        }
        return properties(provider);
    }

    @Override
    public boolean isProviderEnabledForUser(String provider, int userId) {
        return providers().contains(provider) && enabled();
    }

    @Override
    public boolean isLocationEnabledForUser(int userId) {
        return enabled();
    }

    @Override
    public void setLocationEnabledForUser(boolean enabled, int userId) {
        throw lacks(Manifest.permission.WRITE_SECURE_SETTINGS);
    }

    @Override
    public void sendExtraCommand(String provider, String command, Bundle extras) {
        enforceLevel();  // no provider has commands
    }

    // ---- ILocationManager: what the PC does not have.

    private void mockRefused(String packageName) {
        throw new SecurityException(packageName + " from uid " + android.os.Process.myUid() + " not allowed to perform MOCK_LOCATION");
    }

    @Override
    public void addTestProvider(String name, ProviderProperties properties, List<String> tags, String packageName, String attributionTag) {
        mockRefused(packageName);
    }

    @Override
    public void removeTestProvider(String provider, String packageName, String attributionTag) {
        mockRefused(packageName);
    }

    @Override
    public void setTestProviderLocation(String provider, Location location, String packageName, String attributionTag) {
        mockRefused(packageName);
    }

    @Override
    public void setTestProviderEnabled(String provider, boolean enabled, String packageName, String attributionTag) {
        mockRefused(packageName);
    }

    @Override
    public void injectLocation(Location location) {
        throw lacks("android.permission.LOCATION_HARDWARE");
    }

    @Override
    public void addProviderRequestListener(IProviderRequestListener listener) {
        throw lacks("android.permission.INTERACT_ACROSS_USERS");
    }

    /** Accepted for an app that may have the position; no geofence is watched. */
    @Override
    public void requestGeofence(Geofence geofence, PendingIntent intent, String packageName, String attributionTag) {
        if (level(android.os.Process.myUid()) != FINE) {
            throw lacks(Manifest.permission.ACCESS_FINE_LOCATION);
        }
        HostLog.record("location.geofence not watched");
    }

    @Override
    public GnssCapabilities getGnssCapabilities() {
        return new GnssCapabilities.Builder().build();
    }

    @Override
    public String getGnssHardwareModelName() {
        return "";
    }

    @Override
    public boolean isGeocodeAvailable() {
        return false;
    }

    // Answered, or the Geocoder waits a minute for it.
    @Override
    public void reverseGeocode(ReverseGeocodeRequest request, IGeocodeCallback callback) throws RemoteException {
        callback.onError(null);
    }

    @Override
    public void forwardGeocode(ForwardGeocodeRequest request, IGeocodeCallback callback) throws RemoteException {
        callback.onError(null);
    }
}
