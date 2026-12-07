package com.androdos.resourcefixture;

// A6 M-c: a hot method of the app's own code. It runs interpreted until ART's
// JIT compiles it (whole-method code, and on-stack replacement for the running
// loop); the result must be exact whichever code ran.
final class JitProbe {
    private JitProbe() {}

    static int mix(int seed, int rounds) {
        int h = seed;
        for (int i = 0; i < rounds; i++) {
            h = h * 31 + (i ^ (h >>> 7));
            h ^= h << 13;
        }
        return h;
    }

    static String run() {
        int total = 0;
        for (int call = 0; call < 40; call++) {
            total += mix(call, 20000);
        }
        return "jit=" + Integer.toHexString(total);
    }

    static void write(java.io.File files, String result) {
        try (java.io.FileOutputStream out = new java.io.FileOutputStream(new java.io.File(files, "jit.txt"))) {
            out.write(result.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (java.io.IOException ignored) {
        }
    }
}
