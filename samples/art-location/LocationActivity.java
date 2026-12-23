// SPDX-License-Identifier: Apache-2.0
package com.androdos.locationfixture;

import android.Manifest;
import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.location.Geocoder;
import android.location.GnssStatus;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.location.OnNmeaMessageListener;
import android.net.Uri;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Gravity;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;

/**
 * The location fixture (art/framework/LOCATION-HOST.md): asks for the
 * location permission, then uses LocationManager as map apps do, and writes
 * what it saw to files/location.txt, one "name=value" a line, "end=1" last.
 * scripts/location-windows-tests.py sets the PC's side (the decision,
 * ANDRODOS_LOCATION_TEST) and judges. No position is written, only how it
 * compares with the engine's test position (engine/src/location_wire.h: each
 * 0.001 degrees north of the one before, from the point below).
 */
public class LocationActivity extends Activity {
    private static final double LATITUDE = 33.512345, LONGITUDE = 32.487654;
    private static final String FINE = Manifest.permission.ACCESS_FINE_LOCATION;
    private static final String COARSE = Manifest.permission.ACCESS_COARSE_LOCATION;
    private static final String INTENT = "com.androdos.locationfixture.POSITION";

    private final Handler main = new Handler(Looper.getMainLooper());
    private final StringBuilder report = new StringBuilder();
    private LocationManager manager;

    /** What one listener was told. */
    private static final class Heard implements LocationListener {
        final List<Location> positions = new ArrayList<>();
        final StringBuilder switched = new StringBuilder();

        @Override public void onLocationChanged(Location position) {
            positions.add(position);
        }

        @Override public void onProviderEnabled(String provider) {
            switched.append('+').append(provider);
        }

        @Override public void onProviderDisabled(String provider) {
            switched.append('-').append(provider);
        }

        @Override public void onStatusChanged(String provider, int status, Bundle extras) {}
    }

    private final Heard gps = new Heard(), network = new Heard(), passive = new Heard();
    private final List<Location> intents = new ArrayList<>(), current = new ArrayList<>();
    private boolean answered;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        TextView view = new TextView(this);
        view.setBackgroundColor(Color.rgb(0x1b, 0x5e, 0x20));
        view.setTextColor(Color.WHITE);
        view.setTextSize(20);
        view.setGravity(Gravity.CENTER);
        view.setText("Location");
        setContentView(view);
        manager = getSystemService(LocationManager.class);
        main.postDelayed(new Runnable() {
            @Override public void run() {
                // An app that holds the permission from an earlier run asks nothing here: a
                // position could arrive before facts() reads the last one known.
                say("before", held(COARSE) ? "held" : refused());
                // The host's records keep intents; this one carries a position.
                getPackageManager().resolveActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("geo:" + LATITUDE + "," + LONGITUDE)), 0);
                requestPermissions(has(FINE) ? new String[] {FINE, COARSE} : new String[] {COARSE}, 1);
            }
        }, 1500);
    }

    private void say(String key, Object value) {
        report.append(key).append('=').append(value).append('\n');
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), "location.txt"))) {
            out.write(report.toString().getBytes(StandardCharsets.UTF_8));
        } catch (java.io.IOException e) {
            throw new IllegalStateException(e);
        }
    }

    /** Whether the app's manifest requests it. */
    private boolean has(String permission) {
        try {
            String[] names = getPackageManager().getPackageInfo(getPackageName(), PackageManager.GET_PERMISSIONS).requestedPermissions;
            return java.util.Arrays.asList(names).contains(permission);
        } catch (PackageManager.NameNotFoundException e) {
            throw new IllegalStateException(e);
        }
    }

    private boolean held(String permission) {
        return checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
    }

    /** "refused" when every way to a position throws SecurityException. */
    private String refused() {
        int refused = 0;
        try {
            manager.getLastKnownLocation(LocationManager.GPS_PROVIDER);
        } catch (SecurityException e) {
            refused++;
        }
        Heard heard = new Heard();
        try {
            manager.requestLocationUpdates(LocationManager.NETWORK_PROVIDER, 0, 0, heard);
            manager.removeUpdates(heard);
        } catch (SecurityException e) {
            refused++;
        }
        try {
            manager.getCurrentLocation(LocationManager.FUSED_PROVIDER, null, getMainExecutor(), new Consumer<Location>() {
                @Override public void accept(Location position) {}
            });
        } catch (SecurityException e) {
            refused++;
        }
        return refused == 3 && manager.getProviders(true).isEmpty() ? "refused" : "open " + refused;
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] names, int[] results) {
        super.onRequestPermissionsResult(request, names, results);
        say("fine", held(FINE));
        say("coarse", held(COARSE));
        if (!held(COARSE)) {
            say("after", refused());
            say("end", 1);
            return;
        }
        facts();
        listen();
    }

    private void facts() {
        PackageManager packages = getPackageManager();
        say("features", packages.hasSystemFeature(PackageManager.FEATURE_LOCATION) + " " + packages.hasSystemFeature(PackageManager.FEATURE_LOCATION_NETWORK)
                + " " + packages.hasSystemFeature(PackageManager.FEATURE_LOCATION_GPS));
        say("providers", manager.getAllProviders());
        say("enabled", manager.isLocationEnabled() + " " + manager.isProviderEnabled(LocationManager.GPS_PROVIDER));
        say("setting", android.provider.Settings.Secure.getInt(getContentResolver(), "location_mode", -1));
        say("satellites", manager.getProvider(LocationManager.GPS_PROVIDER).requiresSatellite());
        say("geocoder", Geocoder.isPresent());
        say("last", manager.getLastKnownLocation(LocationManager.GPS_PROVIDER) == null ? "none" : "some");
        try {
            manager.addTestProvider("mock", false, false, false, false, false, false, false, 1, 1);
            say("mock", "added");
        } catch (SecurityException e) {
            say("mock", "refused");
        }
        try {
            manager.requestLocationUpdates("no such provider", 0, 0, new Heard());
            say("unknown", "accepted");
        } catch (IllegalArgumentException e) {
            say("unknown", "refused");
        }
        if (held(FINE)) {
            manager.registerGnssStatusCallback(new GnssStatus.Callback() {}, main);
            manager.addNmeaListener(new OnNmeaMessageListener() {
                @Override public void onNmeaMessage(String message, long timestamp) {}
            }, main);
        }
    }

    private void listen() {
        BroadcastReceiver receiver = new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                Location position = intent.getParcelableExtra(LocationManager.KEY_LOCATION_CHANGED);
                if (position != null) {
                    intents.add(position);
                }
            }
        };
        registerReceiver(receiver, new IntentFilter(INTENT), Context.RECEIVER_NOT_EXPORTED);
        final PendingIntent pending = PendingIntent.getBroadcast(this, 0, new Intent(INTENT).setPackage(getPackageName()), PendingIntent.FLAG_MUTABLE);
        manager.requestLocationUpdates(LocationManager.PASSIVE_PROVIDER, 0, 0, passive);
        manager.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1000, 0, gps);
        manager.requestLocationUpdates(LocationManager.NETWORK_PROVIDER, 1000, 0, pending);
        manager.getCurrentLocation(LocationManager.FUSED_PROVIDER, new CancellationSignal(), getMainExecutor(), new Consumer<Location>() {
            @Override public void accept(Location position) {
                answered = true;
                if (position != null) {
                    current.add(position);
                }
            }
        });
        say("listening", 1);
        final long start = SystemClock.elapsedRealtime();
        main.postDelayed(new Runnable() {
            @Override public void run() {
                boolean enough = answered && gps.positions.size() >= (held(FINE) ? 3 : 1) && !intents.isEmpty();
                boolean off = answered && gps.switched.length() > 0;
                if (!enough && !off && SystemClock.elapsedRealtime() - start < 45_000) {
                    main.postDelayed(this, 500);
                    return;
                }
                heard();
                manager.removeUpdates(pending);
                manager.removeUpdates(gps);
                manager.removeUpdates(passive);
                removed(gps.positions.size(), intents.size());
            }
        }, 500);
    }

    private void heard() {
        say("switched", gps.switched.length() == 0 ? "no" : gps.switched);
        say("current", !answered ? "no answer" : current.isEmpty() ? "null" : described(current.get(0), LocationManager.FUSED_PROVIDER));
        say("updates", gps.positions.isEmpty() ? "none" : described(gps.positions.get(0), LocationManager.GPS_PROVIDER));
        say("moves", moves(gps.positions));
        say("intent", intents.isEmpty() ? "none" : described(intents.get(0), LocationManager.NETWORK_PROVIDER));
        say("passive", passive.positions.isEmpty() ? "none" : described(passive.positions.get(0), LocationManager.NETWORK_PROVIDER));
        Location last = manager.getLastKnownLocation(LocationManager.NETWORK_PROVIDER);
        say("known", last == null ? "none" : described(last, LocationManager.NETWORK_PROVIDER));
    }

    /** "exact" or "approximate" for the test position, else what is wrong with it; "real" for any other one. */
    private static String described(Location position, String provider) {
        float[] apart = new float[1];
        Location.distanceBetween(LATITUDE, LONGITUDE, position.getLatitude(), position.getLongitude(), apart);
        if (!provider.equals(position.getProvider()) || position.isFromMockProvider() || !position.hasAccuracy()) {
            return "wrong provider, mock or accuracy: " + position.getProvider();
        }
        long age = SystemClock.elapsedRealtimeNanos() - position.getElapsedRealtimeNanos();
        if (age < 0 || age > 120_000_000_000L || Math.abs(System.currentTimeMillis() - position.getTime()) > 180_000) {
            return "wrong time";
        }
        if (apart[0] > 60_000) {
            return "real";
        }
        boolean exact = Math.abs(position.getLongitude() - LONGITUDE) < 1e-9
                && Math.abs(Math.IEEEremainder(position.getLatitude() - LATITUDE, 0.001)) < 1e-6;
        return exact && position.getAccuracy() == 25 ? "exact"
                : !exact && position.getAccuracy() >= 2000 && !position.hasSpeed() && !position.hasAltitude() ? "approximate" : "neither";
    }

    private static String moves(List<Location> positions) {
        for (int i = 1; i < positions.size(); i++) {
            if (positions.get(i).getLatitude() <= positions.get(i - 1).getLatitude()) {
                return "back";
            }
        }
        return positions.size() < 2 ? "none" : "north";
    }

    /** After removeUpdates nothing comes; then a last listener for the user to take the permission back from. */
    private void removed(final int updates, final int pending) {
        main.postDelayed(new Runnable() {
            @Override public void run() {
                say("removed", gps.positions.size() == updates && intents.size() == pending ? "quiet" : "more came");
                manager.requestLocationUpdates(LocationManager.NETWORK_PROVIDER, 1000, 0, network);
                say("again", 1);
                takenBack(0);
            }
        }, 3000);
    }

    private void takenBack(final int tries) {
        main.postDelayed(new Runnable() {
            @Override public void run() {
                if (held(COARSE) && tries < 60 && !new File(getFilesDir(), "finish").exists()) {
                    takenBack(tries + 1);
                    return;
                }
                if (held(COARSE)) {
                    manager.removeUpdates(network);
                    say("end", 1);
                    return;
                }
                final int before = network.positions.size();
                main.postDelayed(new Runnable() {
                    @Override public void run() {
                        say("taken_back", (network.positions.size() == before ? "quiet " : "more came ") + refused());
                        say("end", 1);
                    }
                }, 3000);
            }
        }, 500);
    }
}
