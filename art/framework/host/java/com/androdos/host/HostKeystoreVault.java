// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

/**
 * Windows DPAPI for the host keystore's per-app master key
 * ({@code CryptProtectData}/{@code CryptUnprotectData} for the current
 * Windows user, no UI, with the app's own entropy). The natives are in
 * art/windows/java/framework_keystore.cpp and are registered by the activity
 * host before the app starts; crypt32.dll is loaded from System32 on first
 * use. Failures are thrown as IOExceptions with the Windows error code: the
 * keystore then refuses to store keys rather than keep them unprotected.
 */
final class HostKeystoreVault {
    private HostKeystoreVault() {}

    /** A DPAPI blob of {@code data}, bound to the current Windows user and {@code entropy}. */
    static native byte[] protect(byte[] data, byte[] entropy) throws java.io.IOException;

    /** The data of a DPAPI blob made by {@link #protect} with the same entropy. */
    static native byte[] unprotect(byte[] blob, byte[] entropy) throws java.io.IOException;
}
