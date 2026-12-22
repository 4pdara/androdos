package com.androdos.appsfixture;

/** A native library that decrypts its own code while it runs (jni/packed.c). */
final class Packed {
    static final String EXPECTED = "untouched 0 same 0 1 2 back 7 0 back 0 8";

    private Packed() {
    }

    static String runOnce() {
        System.loadLibrary("packed");
        return run();
    }

    private static native String run();
}
