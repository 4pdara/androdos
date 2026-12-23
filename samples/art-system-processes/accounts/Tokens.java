// SPDX-License-Identifier: Apache-2.0
package com.androdos.accountfixture;

final class Tokens {
    static final String TYPE = "com.androdos.fixture";

    static {
        System.loadLibrary("accountfixture");
    }

    private Tokens() {}

    static native String make(String name, int uid);
}
