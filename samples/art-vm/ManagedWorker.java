package com.androdos.artvm;

/** Trusted auxiliary fixture; its class is compiled separately from the signed APK. */
public final class ManagedWorker extends Thread {
    private final int seed;
    public volatile int result;

    public ManagedWorker(int seed) { this.seed = seed; }

    @Override public void run() {
        int value = seed;
        for (int i = 0; i < 2048; ++i) {
            value = Integer.rotateLeft(value ^ i, 3) + 0x6d2b79f5;
        }
        result = value;
    }
}
