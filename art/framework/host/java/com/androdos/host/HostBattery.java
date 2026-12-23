// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.Intent;
import android.os.BatteryManager;
import android.os.BatteryProperty;

/**
 * The battery state of a device: the sticky {@code ACTION_BATTERY_CHANGED},
 * which every device has (apps read the intent of
 * {@code registerReceiver(null, filter)} without a null check), and the same
 * facts as BatteryManager's properties.
 *
 * <p>It is the PC's own state, as Windows tells it. A PC without a battery is a
 * device powered from the wall: external power, no battery ({@code
 * EXTRA_PRESENT} false), full. An empty or unknown level would hold back what
 * apps do only with enough power (WorkManager's constraints, camera and update
 * screens). What Windows does not tell (current, charge, temperature, voltage)
 * is unsupported or 0, never invented.
 */
final class HostBattery {
    private static final int LEVEL = 127;
    private static final int EXTERNAL = 128;
    private static final int PRESENT = 256;
    private static final int CHARGING = 512;
    /** config_lowBatteryWarningLevel. */
    private static final int LOW = 15;

    /** What receivers were told last; -1 before anything asked. */
    private static int told = -1;

    private HostBattery() {}

    /** On the watch's thread (HostNetwork), every few seconds: receivers hear of a change. */
    static void check() {
        int now = HostNetwork.power();
        int before;
        synchronized (HostBattery.class) {
            before = told;
            if (before == -1 || before == now) {
                return;
            }
            told = now;
        }
        HostBroadcasts.sticky(state(now));
        if ((before & EXTERNAL) != (now & EXTERNAL)) {
            HostBroadcasts.sticky(new Intent((now & EXTERNAL) != 0 ? Intent.ACTION_POWER_CONNECTED : Intent.ACTION_POWER_DISCONNECTED));
        }
        if (low(before) != low(now)) {
            HostBroadcasts.sticky(new Intent(low(now) ? Intent.ACTION_BATTERY_LOW : Intent.ACTION_BATTERY_OKAY));
        }
    }

    private static boolean low(int power) {
        return (power & EXTERNAL) == 0 && (power & LEVEL) <= LOW;
    }

    private static int status(int power) {
        if ((power & CHARGING) != 0) {
            return BatteryManager.BATTERY_STATUS_CHARGING;
        }
        if ((power & EXTERNAL) == 0) {
            return BatteryManager.BATTERY_STATUS_DISCHARGING;
        }
        return (power & LEVEL) == 100 ? BatteryManager.BATTERY_STATUS_FULL : BatteryManager.BATTERY_STATUS_NOT_CHARGING;
    }

    /** The state now; the first question starts the watch that tells of changes. */
    static Intent state() {
        HostNetwork.now();
        int now = HostNetwork.power();
        synchronized (HostBattery.class) {
            if (told == -1) {
                told = now;
            }
        }
        return state(now);
    }

    /** As BatteryService.sendBatteryChangedIntentLocked fills it. */
    private static Intent state(int power) {
        Intent intent = new Intent(Intent.ACTION_BATTERY_CHANGED);
        intent.addFlags(Intent.FLAG_RECEIVER_REGISTERED_ONLY | Intent.FLAG_RECEIVER_REPLACE_PENDING);
        intent.putExtra(BatteryManager.EXTRA_SEQUENCE, 1);
        intent.putExtra(BatteryManager.EXTRA_STATUS, status(power));
        intent.putExtra(BatteryManager.EXTRA_HEALTH, BatteryManager.BATTERY_HEALTH_UNKNOWN);
        intent.putExtra(BatteryManager.EXTRA_PRESENT, (power & PRESENT) != 0);
        intent.putExtra(BatteryManager.EXTRA_LEVEL, power & LEVEL);
        intent.putExtra(BatteryManager.EXTRA_BATTERY_LOW, low(power));
        intent.putExtra(BatteryManager.EXTRA_SCALE, 100);
        intent.putExtra(BatteryManager.EXTRA_ICON_SMALL, (power & EXTERNAL) != 0
                ? com.android.internal.R.drawable.stat_sys_battery_charge : com.android.internal.R.drawable.stat_sys_battery);
        intent.putExtra(BatteryManager.EXTRA_PLUGGED, (power & EXTERNAL) != 0 ? BatteryManager.BATTERY_PLUGGED_AC : 0);
        intent.putExtra(BatteryManager.EXTRA_VOLTAGE, 0);
        intent.putExtra(BatteryManager.EXTRA_TEMPERATURE, 0);
        intent.putExtra(BatteryManager.EXTRA_TECHNOLOGY, "");
        intent.putExtra(BatteryManager.EXTRA_INVALID_CHARGER, 0);
        intent.putExtra(BatteryManager.EXTRA_MAX_CHARGING_CURRENT, 0);
        intent.putExtra(BatteryManager.EXTRA_MAX_CHARGING_VOLTAGE, 0);
        intent.putExtra(BatteryManager.EXTRA_CHARGE_COUNTER, 0);
        return intent;
    }

    static boolean charging() {
        return (HostNetwork.power() & EXTERNAL) != 0;  // as BatteryStats counts it: on external power
    }

    /** IBatteryPropertiesRegistrar.getProperty: 0, or healthd's NAME_NOT_FOUND for what is not known. */
    static int property(int id, BatteryProperty property) {
        switch (id) {
            case BatteryManager.BATTERY_PROPERTY_CAPACITY:
                property.setLong(HostNetwork.power() & LEVEL);
                return 0;
            case BatteryManager.BATTERY_PROPERTY_STATUS:
                property.setLong(status(HostNetwork.power()));
                return 0;
            default:
                return -2;
        }
    }
}
