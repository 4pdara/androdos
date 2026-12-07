package com.androdos.compiled;

// A6 M1/M-a fixture. dex2oat.exe compiles this class on Windows; the engine loads
// the odex inside the AppContainer and runs these methods as compiled x86-64 code
// (art/windows/java/compiled_test.cpp). The same bytes under a second name, whose
// odex lacks the thread-register key, run interpreted as the reference.
public final class CompiledFixture {
    static final class Holder {
        int value;
        Holder(int value) { this.value = value; }
    }

    // Read through a field so the compiler cannot prove it null: the null
    // dereference below is an implicit check (a fault at a small address).
    static Holder holder;

    private CompiledFixture() {}

    // Loops (suspend checks), arithmetic, allocation, an array and a virtual call.
    public static int checksum(int n) {
        int[] values = new int[n];
        long sum = 0;
        for (int i = 0; i < n; i++) {
            values[i] = (i * 31 + 7) % 1013;
        }
        for (int i = 0; i < n; i++) {
            sum += values[i] * (long) (i + 1);
            sum ^= (sum >>> 13);
        }
        Holder box = new Holder((int) (sum & 0x7fffffff));
        return box.value + String.valueOf(n).length();
    }

    public static int read(Holder h) {
        return h.value;
    }

    // 1 when compiled code's implicit null check raised a NullPointerException that
    // compiled code caught.
    public static int nullCheck() {
        try {
            return read(holder);
        } catch (NullPointerException e) {
            return e.getClass() == NullPointerException.class ? 1 : -1;
        }
    }

    static volatile int collections;

    static final class Collector extends Thread {
        @Override
        public void run() {
            for (int i = 0; i < 20; i++) {
                System.gc();
                collections = i + 1;
            }
        }
    }

    // A loop without calls or allocation: the GC can stop this thread only at the
    // loop's suspend check, which calls pTestSuspend when a suspension is requested.
    static int spin(int n) {
        int s = 0;
        for (int i = 0; i < n; i++) {
            s += i ^ (s >>> 3);
        }
        return s;
    }

    // Rounds of compiled spinning while another thread runs 20 collections.
    public static int suspendUnderCollections() throws InterruptedException {
        collections = 0;
        Collector collector = new Collector();
        collector.start();
        int rounds = 0;
        int sink = 0;
        while (collections < 20) {
            sink += spin(4096);
            rounds++;
        }
        collector.join();
        return sink == 1 ? -1 : rounds;
    }

    static int depth;

    static int recurse(int n) {
        depth = n;
        return recurse(n + 1) + 1;
    }

    // Depth reached when compiled code's stack probe raised a StackOverflowError
    // that compiled code caught (positive), or -1.
    public static int stackOverflow() {
        depth = 0;
        try {
            return recurse(0);
        } catch (StackOverflowError e) {
            return depth > 0 ? depth : -1;
        }
    }
}
