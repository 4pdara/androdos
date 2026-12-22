// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
package com.androdos.host;

import android.os.Build;

/**
 * Which native code an app runs (docs/ARM-TRANSLATION.md): its x86_64 libraries, or, when it has
 * none, its arm64-v8a ones, translated. One app process runs one ABI, and the app is told that
 * one, as Android's native bridge does for a translated app (libnativebridge's app environment:
 * Build.CPU_ABI, Build.SUPPORTED_ABIS and os.arch): an app that picks a library by them then
 * finds the one that runs.
 */
final class HostAppAbi {
    static final String ARM64 = "arm64-v8a";
    private HostAppAbi() {}

    /**
     * The ABIs to look for in the app's APKs, best first. With the engine's ANDRODOS_APP_ABI=arm64-v8a
     * (tests: an app that has both runs as ARM) the ABI property says so from the start (framework_services.cpp).
     */
    static String[] wanted() {
        return Build.SUPPORTED_ABIS.length > 0 && ARM64.equals(Build.SUPPORTED_ABIS[0]) ? new String[] {ARM64} : new String[] {"x86_64", ARM64};
    }

    /** The app's libraries are for {@code abi}: before any code of the app runs. */
    static void chosen(String abi) {
        if (!ARM64.equals(abi)) {
            return;
        }
        try {
            // Static finals of an initialized class: written where they are (the class object).
            set("CPU_ABI", ARM64);
            set("SUPPORTED_ABIS", new String[] {ARM64});
            set("SUPPORTED_64_BIT_ABIS", new String[] {ARM64});
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException("Build has no ABI fields", e);
        }
        System.setUnchangeableSystemProperty("os.arch", "aarch64");
        System.err.println("ANDRODOS_APP_ABI=" + ARM64 + " translated=1");
    }

    private static void set(String name, Object value) throws ReflectiveOperationException {
        java.lang.reflect.Field field = Build.class.getDeclaredField(name);
        jdk.internal.misc.Unsafe.getUnsafe().putObject(Build.class, field.getOffset(), value);
    }
}
