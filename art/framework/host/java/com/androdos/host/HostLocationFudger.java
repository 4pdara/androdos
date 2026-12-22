/*
 * Copyright (C) 2020 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
package com.androdos.host;

import android.location.Location;
import android.os.SystemClock;

import java.util.Random;

/**
 * The position an app with only ACCESS_COARSE_LOCATION gets: Android 16's
 * LocationFudger (services/core, com.android.server.location.fudger) without
 * its population density part. A random offset that moves slowly hides the
 * crossing of a grid line, then the position is snapped to a grid; what else
 * could tell more (altitude, speed, bearing, extras) is removed. Modified for
 * AndroDos: one position at a time, the clock and the grid's size are fixed.
 */
final class HostLocationFudger {
    /** The grid, and the best accuracy of a coarse position (SettingsHelper's default). */
    static final float ACCURACY_M = 2000;

    private static final long OFFSET_UPDATE_INTERVAL_MS = 60 * 60 * 1000;
    private static final double NEW_WEIGHT = 0.03;
    // The deviation of the offset stays the same as it moves.
    private static final double OLD_WEIGHT = Math.sqrt(1 - NEW_WEIGHT * NEW_WEIGHT);
    private static final int APPROXIMATE_METERS_PER_DEGREE_AT_EQUATOR = 111_000;
    // One meter from the pole, so that its cosine is not zero.
    private static final double MAX_LATITUDE = 90.0 - (1.0 / APPROXIMATE_METERS_PER_DEGREE_AT_EQUATOR);

    private final Random random;
    private double latitudeOffsetM;
    private double longitudeOffsetM;
    private long nextUpdateRealtimeMs;
    private Location cachedFine;
    private Location cachedCoarse;

    HostLocationFudger(Random random) {
        this.random = random;
        latitudeOffsetM = nextOffset();
        longitudeOffsetM = nextOffset();
        nextUpdateRealtimeMs = SystemClock.elapsedRealtime() + OFFSET_UPDATE_INTERVAL_MS;
    }

    synchronized Location coarse(Location fine) {
        if (fine == cachedFine) {
            return cachedCoarse;
        }
        long now = SystemClock.elapsedRealtime();
        if (now >= nextUpdateRealtimeMs) {
            latitudeOffsetM = OLD_WEIGHT * latitudeOffsetM + NEW_WEIGHT * nextOffset();
            longitudeOffsetM = OLD_WEIGHT * longitudeOffsetM + NEW_WEIGHT * nextOffset();
            nextUpdateRealtimeMs = now + OFFSET_UPDATE_INTERVAL_MS;
        }
        // Only what a coarse position may have is taken over.
        Location coarse = new Location(fine.getProvider());
        coarse.setTime(fine.getTime());
        coarse.setElapsedRealtimeNanos(fine.getElapsedRealtimeNanos());
        double latitude = wrapLatitude(fine.getLatitude());
        double longitude = wrapLongitude(fine.getLongitude());
        // The longitude first, with the latitude before its offset.
        longitude += wrapLongitude(metersToDegreesLongitude(longitudeOffsetM, latitude));
        latitude += wrapLatitude(metersToDegreesLatitude(latitudeOffsetM));
        // The latitude first: the longitude's grid depends on it and would tell of it.
        double latitudeGrid = metersToDegreesLatitude(ACCURACY_M);
        latitude = wrapLatitude(Math.round(latitude / latitudeGrid) * latitudeGrid);
        double longitudeGrid = metersToDegreesLongitude(ACCURACY_M, latitude);
        longitude = wrapLongitude(Math.round(longitude / longitudeGrid) * longitudeGrid);
        coarse.setLatitude(latitude);
        coarse.setLongitude(longitude);
        coarse.setAccuracy(Math.max(ACCURACY_M, fine.getAccuracy()));
        cachedFine = fine;
        cachedCoarse = coarse;
        return coarse;
    }

    private double nextOffset() {
        return random.nextGaussian() * (ACCURACY_M / 4.0);
    }

    private static double wrapLatitude(double latitude) {
        return Math.max(-MAX_LATITUDE, Math.min(MAX_LATITUDE, latitude));
    }

    private static double wrapLongitude(double longitude) {
        longitude %= 360.0;
        if (longitude >= 180.0) {
            longitude -= 360.0;
        }
        if (longitude < -180.0) {
            longitude += 360.0;
        }
        return longitude;
    }

    private static double metersToDegreesLatitude(double distance) {
        return distance / APPROXIMATE_METERS_PER_DEGREE_AT_EQUATOR;
    }

    private static double metersToDegreesLongitude(double distance, double latitude) {
        double cosine = Math.cos(Math.toRadians(latitude));
        return cosine == 0.0 ? 0.0001 : distance / APPROXIMATE_METERS_PER_DEGREE_AT_EQUATOR / cosine;
    }
}
