// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

/**
 * The app's side of the engine's location broker (natives in
 * art/windows/java/framework_location.cpp, records in
 * engine/src/location_wire.h).
 */
final class HostLocationSource {
    static final int QUERY = 1;
    static final int LISTEN = 2;
    static final int STOP = 3;

    static final int STATE = 1;
    static final int FIX = 2;

    static final int ON = 1;
    static final int OFF = 2;
    static final int UNAVAILABLE = 3;
    static final int REFUSED = 4;

    static final int SATELLITE = 1;

    static final int ALTITUDE = 1;
    static final int SEA_LEVEL_ALTITUDE = 2;
    static final int SPEED = 4;
    static final int BEARING = 8;
    static final int ALTITUDE_ACCURACY = 16;

    private HostLocationSource() {}

    /** Whether the engine offers the PC's location to this run (product runs). */
    static native boolean available();

    static native boolean send(int verb, int intervalMillis, boolean precise);

    /** The next record of the engine: STATE, FIX, or 0 when no more come. Waits; one thread calls it. */
    static native int receive(long[] numbers, double[] values);
}
