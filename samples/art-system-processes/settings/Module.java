// SPDX-License-Identifier: Apache-2.0
package com.androdos.settingsfixture;

/** Code this package unpacks into its own data for others, as Google Play Services does with what it downloads. */
public class Module {
    public static String name(int number) {
        return "module " + number + " " + android.os.Process.myUid();
    }
}
