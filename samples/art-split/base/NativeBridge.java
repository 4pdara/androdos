// SPDX-License-Identifier: Apache-2.0
package com.androdos.splitfixture;

/** The natives of libsplitnative.so, which only the x86_64 ABI split holds. */
final class NativeBridge {
    private NativeBridge() {}

    static native int nativeSum(int n);

    static native String nativeName();
}
