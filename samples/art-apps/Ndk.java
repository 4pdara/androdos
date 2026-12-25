package com.androdos.appsfixture;

import android.graphics.Bitmap;
import android.graphics.SurfaceTexture;
import android.hardware.HardwareBuffer;
import android.os.SharedMemory;
import android.system.ErrnoException;

import dalvik.annotation.optimization.CriticalNative;

import java.io.File;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;

/** The NDK's system libraries, called from native code (jni/ndk.c). */
final class Ndk {
    static final String[] CHECKS = {"trace", "resolver", "log", "choreographer", "services",
        "shared_memory", "hardware_buffer", "fonts", "image", "surface_texture", "media_format",
        "media_audio", "media_images", "image_textures", "media_video", "surface_control", "critical", "stop_threads", "own_pages", "reserved_address", "java_file", "watch", "seals", "environment", "thread_ends", "java_threads", "fences", "ads"};

    private Ndk() {
    }

    // Called with these arguments alone: no JNIEnv, no class (YouTube's protobuf arenas). One is found
    // by its name, the others are registered by the library.
    @CriticalNative private static native long found(long first, long second);
    @CriticalNative private static native long registered(long first, int second, double third);
    @CriticalNative private static native int nothing();
    private static native boolean register();

    private static native String stopThreads();

    private static native String ownPages();
    private static native String seals();

    private static native String environment();
    /** null: the name was found, by every way that native code has. */
    static native String lookup(String name);
    private static native String threadEnds();

    private static native String reservedAddress();

    private static String critical() {
        if (!register()) {
            return "register";
        }
        long sum = 0;
        for (int i = 1; i <= 20000; i++) {  // compiled on the way: the call is made another way then
            long high = 0x7ff2_0000_0000L + i;
            if (found(high, i) != high * 3 + i) {
                return "found: call " + i;
            }
            if (registered(high, i, 0.5) != high + 2L * i + 1) {
                return "registered: call " + i;
            }
            sum += nothing();
        }
        return sum == 20000L * 7 ? null : "nothing: " + sum;
    }

    private static native String useFile(int fd);
    private static native String closeFile(int fd);

    /** A file that Java opened, used by native code through its number: androidx DataStore's counter (MDY) does this, and players of picked files. */
    private static String javaFile(File file) {
        file.delete();
        try (android.os.ParcelFileDescriptor opened = android.os.ParcelFileDescriptor.open(file,
                android.os.ParcelFileDescriptor.MODE_READ_WRITE | android.os.ParcelFileDescriptor.MODE_CREATE)) {
            String wrong = useFile(opened.getFd());
            if (wrong != null) {
                return wrong;
            }
            byte[] read = new byte[4];
            int count = new java.io.FileInputStream(opened.getFileDescriptor()).read(read);  // goes on where native code stopped
            if (count != 4 || !"java".equals(new String(read, 0, 4)) || file.length() != 4096) {
                return "Java read " + count + " " + java.util.Arrays.toString(read) + " of " + file.length();
            }
        } catch (java.io.IOException e) {
            return e.toString();
        }
        int number;
        try {
            number = android.os.ParcelFileDescriptor.open(file, android.os.ParcelFileDescriptor.MODE_READ_ONLY).detachFd();
        } catch (java.io.IOException e) {
            return e.toString();
        }
        String wrong = closeFile(number);
        return wrong != null ? wrong : file.delete() ? null : "not deleted";
    }

    /** Threads that Java starts and native code knows (samples/native/java_threads.h): null when right. */
    static String javaThreads() {
        String wrong = prepareJavaThreads();
        if (wrong != null) {
            return wrong;
        }
        Thread[] threads = new Thread[6];
        for (int i = 0; i < threads.length; i++) {
            final int index = i;
            threads[i] = new Thread("native knows " + i) {
                @Override
                public void run() {
                    javaThread(index);
                }
            };
            threads[i].start();
        }
        wrong = stopJavaThreads();
        try {
            for (Thread thread : threads) {
                thread.join(20000);
            }
        } catch (InterruptedException e) {
            return e.toString();
        }
        String ended = javaThreadsEnded();
        return wrong != null ? wrong : ended;
    }

    private static native String prepareJavaThreads();

    private static native void javaThread(int index);

    private static native String stopJavaThreads();

    private static native String javaThreadsEnded();

    private static native String fences();

    /** null when right, else what was wrong. */
    static String run(String name, File cache) {
        System.loadLibrary("ndk");
        switch (name) {
            case "trace":
                return trace();
            case "java_file":
                return javaFile(new File(cache, "java file.bin"));
            case "watch":
                File watched = new File(cache, "watched");
                watched.mkdirs();
                return watch(watched.getPath());
            case "ads":
                return ads();
            case "environment": {
                // One environment for Java and native code, whichever of them sets a variable.
                try {
                    android.system.Os.setenv("ANDRODOS_FROM_JAVA", "one", true);
                } catch (android.system.ErrnoException e) {
                    return e.toString();
                }
                String wrong = environment();
                String back = android.system.Os.getenv("ANDRODOS_FROM_NATIVE");
                return wrong != null ? wrong : "two".equals(back) ? null : "Os.getenv: " + back;
            }
            case "seals":
                return seals();
            case "thread_ends":
                return threadEnds();
            case "own_pages":
                return ownPages();
            case "reserved_address":
                return reservedAddress();
            case "stop_threads":
                return stopThreads();
            case "java_threads":
                return javaThreads();
            case "fences":
                return fences();
            case "critical":
                return critical();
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
            case "fonts":
                return fonts();
            case "image":
                return image(Bitmap.createBitmap(new int[] {0xffff0000, 0x800000ff}, 2, 1, Bitmap.Config.ARGB_8888));
            case "surface_texture":
                SurfaceTexture texture = new SurfaceTexture(false);
                texture.setDefaultBufferSize(8, 6);
                String error = texture(texture);
                texture.release();
                return error;
            case "media_format":
                return format();
            case "media_audio":
                return audio();
            case "media_images":
                return images();
            case "image_textures":
                try (HardwareBuffer buffer = HardwareImages.buffer()) {
                    return textures(buffer);
                }
            case "media_video":
                return video(cache.getPath() + "/ndk.webm");
            case "surface_control":
                return layers();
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

    private static native String watch(String folder);

    private static native String resolver();

    private static native String ads();

    private static native String log();

    private static native String choreographer();

    private static native String services();

    private static native String memory(SharedMemory memory);

    private static native String buffer(HardwareBuffer buffer);

    private static native String fonts();

    private static native String image(Bitmap bitmap);

    private static native String texture(SurfaceTexture texture);

    private static native String format();

    private static native String audio();

    private static native String images();

    private static native String textures(HardwareBuffer buffer);

    private static native String layers();

    private static native String video(String path);
}
