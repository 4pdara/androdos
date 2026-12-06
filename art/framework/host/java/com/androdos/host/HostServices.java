// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

/** Installs the AndroDos host services once per VM. Called by the engine. */
public final class HostServices {
    private static boolean installed;

    private HostServices() {}

    public static synchronized void install() {
        if (installed) {
            throw new IllegalStateException("AndroDos host services are already installed");
        }
        HostServiceManager.register("activity", new HostActivityManager().asBinder());
        HostSecurity.install();
        installed = true;
    }
}
