// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.BatteryManager;
import android.os.Binder;
import android.os.IBinder;
import com.android.internal.app.IBatteryStats;

/**
 * Host side of {@code IBatteryStats} ({@code batterystats}), which
 * SystemServiceRegistry needs to build a {@link BatteryManager} (without it
 * {@code getSystemService(BATTERY_SERVICE)} is null: NewPipe failed at start,
 * matrix run 49181225572). The host keeps no battery statistics: every
 * statistics call is accepted and records nothing. The registry needs the
 * battery property registrar ({@code batteryproperties}) as well (run
 * 49236705704): {@link Properties} answers every property as not found
 * (healthd's NAME_NOT_FOUND), so BatteryManager's properties read as
 * unsupported (Integer.MIN_VALUE / Long.MIN_VALUE), as on a device without a
 * battery.
 */
final class HostBatteryStats extends IBatteryStats.Default {
    static final String DESCRIPTOR = "com.android.internal.app.IBatteryStats";
    static final String SERVICE = "batterystats";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostBatteryStats() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    /** {@code IBatteryPropertiesRegistrar} ({@code batteryproperties}): no property is known. */
    static final class Properties extends android.os.IBatteryPropertiesRegistrar.Default {
        static final String DESCRIPTOR = "android.os.IBatteryPropertiesRegistrar";
        static final String SERVICE = "batteryproperties";
        private static final int NAME_NOT_FOUND = -2;
        private final Binder binder = new Binder(DESCRIPTOR);

        Properties() {
            binder.attachInterface(this, DESCRIPTOR);
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public int getProperty(int id, android.os.BatteryProperty property) {
            return NAME_NOT_FOUND;
        }
    }
}
