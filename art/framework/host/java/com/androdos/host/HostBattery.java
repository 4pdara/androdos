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
 * <p>The host is not told of the PC's battery or power supply, so it says what
 * a device that is powered from the wall says: external power, no battery
 * ({@code EXTRA_PRESENT} false), full. An empty or unknown level would hold
 * back what apps do only with enough power (WorkManager's constraints, camera
 * and update screens). What only a battery has (current, charge, temperature,
 * voltage) is unsupported or 0, never invented.
 */
final class HostBattery {
    private static final int LEVEL = 100;

    private HostBattery() {}

    /** As BatteryService.sendBatteryChangedIntentLocked fills it. */
    static Intent state() {
        Intent intent = new Intent(Intent.ACTION_BATTERY_CHANGED);
        intent.addFlags(Intent.FLAG_RECEIVER_REGISTERED_ONLY | Intent.FLAG_RECEIVER_REPLACE_PENDING);
        intent.putExtra(BatteryManager.EXTRA_SEQUENCE, 1);
        intent.putExtra(BatteryManager.EXTRA_STATUS, BatteryManager.BATTERY_STATUS_FULL);
        intent.putExtra(BatteryManager.EXTRA_HEALTH, BatteryManager.BATTERY_HEALTH_UNKNOWN);
        intent.putExtra(BatteryManager.EXTRA_PRESENT, false);
        intent.putExtra(BatteryManager.EXTRA_LEVEL, LEVEL);
        intent.putExtra(BatteryManager.EXTRA_BATTERY_LOW, false);
        intent.putExtra(BatteryManager.EXTRA_SCALE, 100);
        intent.putExtra(BatteryManager.EXTRA_ICON_SMALL, com.android.internal.R.drawable.stat_sys_battery_charge);
        intent.putExtra(BatteryManager.EXTRA_PLUGGED, BatteryManager.BATTERY_PLUGGED_AC);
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
        return true;  // on external power and full, as BatteryStats counts it
    }

    /** IBatteryPropertiesRegistrar.getProperty: 0, or healthd's NAME_NOT_FOUND for what is not known. */
    static int property(int id, BatteryProperty property) {
        switch (id) {
            case BatteryManager.BATTERY_PROPERTY_CAPACITY:
                property.setLong(LEVEL);
                return 0;
            case BatteryManager.BATTERY_PROPERTY_STATUS:
                property.setLong(BatteryManager.BATTERY_STATUS_FULL);
                return 0;
            default:
                return -2;
        }
    }
}
