// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The engine's own way to hardware buffers (ndk_buffer.cpp), for the resource
// module: ImageReader's pictures, bitmaps over a buffer and EGL images of one.
// An app may allocate buffers for the processor only; the engine makes one
// with any usage, for pixels that are complete when it is made and that nobody
// changes afterwards.
#pragma once
#include <jni.h>
#include <cstddef>
#include <cstdint>

struct AHardwareBuffer;
struct AndroDosBufferView {
    uint32_t width,height,layers,format;uint64_t usage,id;
    uint32_t planes;  // of a YUV format Y, U, V; else 1
    struct {unsigned char* data;uint32_t pixel,row;} plane[3];  // bytes to the next pixel and to the next row
};
struct AndroDosBufferBridge {
    // Zeroed memory of its own; null for a format or a size no buffer has.
    AHardwareBuffer* (*make)(uint32_t width,uint32_t height,uint32_t format,uint64_t usage);
    // Over the caller's pixels (one plane, stride pixels a row), until drop(context) once the last
    // reference is gone, on any thread. Null: not made, and drop is not called.
    AHardwareBuffer* (*wrap)(uint32_t width,uint32_t height,uint32_t format,uint64_t usage,uint32_t stride,void* pixels,void (*drop)(void*),void* context);
    void (*release)(AHardwareBuffer*);
    // A new reference, or null when the pointer (an app gave it) is no buffer's.
    AHardwareBuffer* (*hold)(const void*);
    void (*view)(const AHardwareBuffer*,AndroDosBufferView*);
    // android.hardware.HardwareBuffer: a new reference to its buffer (null once closed), and a new object over a buffer.
    AHardwareBuffer* (*from_java)(JNIEnv*,jobject);
    jobject (*to_java)(JNIEnv*,AHardwareBuffer*);
};
const AndroDosBufferBridge* AndroDosBufferBridgeGet();  // in the VM's module; it exports AndroDosArtVmBufferBridge
