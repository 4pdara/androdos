// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
package com.androdos.host;

import android.os.Build;

/**
 * Which native code an app runs (docs/ARM-TRANSLATION.md): its x86_64 libraries, or, when it has
 * none, its arm64-v8a ones, or else its 32-bit ARM ones, both translated. One app process runs one
 * ABI, and the app is told that one, as Android's native bridge does for a translated app
 * (libnativebridge's app environment: Build.CPU_ABI, Build.SUPPORTED_ABIS and os.arch): an app that
 * picks a library by them then finds the one that runs. ART and Java stay 64-bit in all of them.
 */
final class HostAppAbi {
    static final String ARM64 = "arm64-v8a";
    static final String ARM32 = "armeabi-v7a";
    /** Older 32-bit libraries, for ARMv5 and later: every ARMv7 device runs them too. */
    static final String ARMEABI = "armeabi";
    private HostAppAbi() {}

    /**
     * The ABIs to look for in the app's APKs, best first. With the engine's ANDRODOS_APP_ABI
     * (tests: an app that has several runs as that one) the ABI property says so from the start
     * (framework_services.cpp).
     */
    static String[] wanted() {
        String first = Build.SUPPORTED_ABIS.length > 0 ? Build.SUPPORTED_ABIS[0] : "";
        if (first.equals(ARM64)) {
            return new String[] {ARM64};
        }
        if (first.equals(ARM32)) {
            return new String[] {ARM32, ARMEABI};
        }
        return new String[] {"x86_64", ARM64, ARM32, ARMEABI};
    }

    /** The app's libraries are for {@code abi}: before any code of the app runs. */
    static void chosen(String abi) {
        boolean arm32 = ARM32.equals(abi) || ARMEABI.equals(abi);
        if (!arm32 && !ARM64.equals(abi)) {
            return;
        }
        try {
            // Static finals of an initialized class: written where they are (the class object).
            if (arm32) {  // as on a phone that has 32-bit code only
                set("CPU_ABI", ARM32);
                set("CPU_ABI2", ARMEABI);
                set("SUPPORTED_ABIS", new String[] {ARM32, ARMEABI});
                set("SUPPORTED_32_BIT_ABIS", new String[] {ARM32, ARMEABI});
                set("SUPPORTED_64_BIT_ABIS", new String[0]);
            } else {
                set("CPU_ABI", ARM64);
                set("SUPPORTED_ABIS", new String[] {ARM64});
                set("SUPPORTED_64_BIT_ABIS", new String[] {ARM64});
            }
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException("Build has no ABI fields", e);
        }
        System.setUnchangeableSystemProperty("os.arch", arm32 ? "armv8l" : "aarch64");
        System.err.println("ANDRODOS_APP_ABI=" + abi + " translated=1");
    }

    private static void set(String name, Object value) throws ReflectiveOperationException {
        java.lang.reflect.Field field = Build.class.getDeclaredField(name);
        jdk.internal.misc.Unsafe.getUnsafe().putObject(Build.class, field.getOffset(), value);
    }
}
