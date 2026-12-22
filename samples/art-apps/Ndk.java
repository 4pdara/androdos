package com.androdos.appsfixture;

/** The NDK's system libraries, called from native code (jni/ndk.c). */
final class Ndk {
    static final String[] CHECKS = {"trace"};

    private Ndk() {
    }

    /** null when right, else what was wrong. */
    static String run(String name) {
        System.loadLibrary("ndk");
        switch (name) {
            case "trace":
                return trace();
            default:
                return "no check " + name;
        }
    }

    private static native String trace();
}
