package com.androdos.appsfixture;

import android.hardware.HardwareBuffer;
import android.os.SharedMemory;
import android.system.ErrnoException;

import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;

/** The NDK's system libraries, called from native code (jni/ndk.c). */
final class Ndk {
    static final String[] CHECKS = {"trace", "resolver", "log", "choreographer", "services",
        "shared_memory", "hardware_buffer"};

    private Ndk() {
    }

    /** null when right, else what was wrong. */
    static String run(String name) {
        System.loadLibrary("ndk");
        switch (name) {
            case "trace":
                return trace();
            case "resolver":
                return resolver();
            case "log":
                return log();
            case "choreographer":
                return choreographer();
            case "services":
                return services();
            case "shared_memory":
                return sharedMemory();
            case "hardware_buffer":
                try (HardwareBuffer buffer = HardwareBuffer.create(5, 3, HardwareBuffer.RGBA_8888, 1,
                        HardwareBuffer.USAGE_CPU_READ_OFTEN | HardwareBuffer.USAGE_CPU_WRITE_OFTEN)) {
                    return buffer.getWidth() == 5 && buffer.getId() != 0 ? buffer(buffer) : "HardwareBuffer.create";
                }
            default:
                return "no check " + name;
        }
    }

    private static String sharedMemory() {
        try (SharedMemory memory = SharedMemory.create("java", 8192)) {
            ByteBuffer bytes = memory.mapReadWrite();
            bytes.put("java".getBytes(StandardCharsets.US_ASCII));
            String error = memory(memory);
            byte[] written = new byte[6];
            bytes.position(4096);
            bytes.get(written);
            SharedMemory.unmap(bytes);
            return error != null ? error : new String(written, StandardCharsets.US_ASCII).equals("native") ? null : "Java does not see the native bytes";
        } catch (ErrnoException e) {
            return e.toString();
        }
    }

    private static native String trace();

    private static native String resolver();

    private static native String log();

    private static native String choreographer();

    private static native String services();

    private static native String memory(SharedMemory memory);

    private static native String buffer(HardwareBuffer buffer);
}
