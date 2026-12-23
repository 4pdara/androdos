// SPDX-License-Identifier: Apache-2.0
package com.android.providers.calendar;

/** What the build's flag generator makes of calendarprovider_flags.aconfig: one flag, off. */
final class Flags {
    private Flags() {}

    static boolean deferPostInitializeWork() {
        return false;
    }
}
