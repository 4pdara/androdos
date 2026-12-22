// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The NDK asset API of the resource module, as a table of Windows-convention
// functions (ndk_assets.cpp), for the engine's libandroid.so forwarders
// (art/windows/java/app_native.cpp). Opaque handles are void*.
#pragma once
#include <jni.h>
#include <stddef.h>
#include <stdint.h>
struct AndroDosNdkAssets {
    size_t size;
    void* (*manager_from_java)(JNIEnv*, jobject);
    void* (*manager_open)(void*, const char*, int);
    void* (*manager_open_dir)(void*, const char*);
    const char* (*dir_next_file_name)(void*);
    void (*dir_rewind)(void*);
    void (*dir_close)(void*);
    int (*read)(void*, void*, size_t);
    int64_t (*seek64)(void*, int64_t, int);
    void (*close)(void*);
    const void* (*buffer)(void*);
    int64_t (*length64)(void*);
    int64_t (*remaining64)(void*);
    int (*is_allocated)(void*);
    // AAsset_openFileDescriptor64's range: 0 and the asset's start and length
    // in its APK when it lies there uncompressed, -1 otherwise (ndk_assets.cpp).
    int (*file_range64)(void*, int64_t*, int64_t*);
};
// libjnigraphics.so's AndroidBitmap_getInfo, _lockPixels and _unlockPixels
// (ndk_assets.cpp; only in a build with the Java Canvas profile). The info
// layout is the NDK's AndroidBitmapInfo.
struct AndroDosBitmapInfo {uint32_t width,height,stride;int32_t format;uint32_t flags;};
struct AndroDosNdkBitmaps {
    size_t size;
    int (*get_info)(JNIEnv*, jobject, AndroDosBitmapInfo*);
    int (*lock_pixels)(JNIEnv*, jobject, void**);
    int (*unlock_pixels)(JNIEnv*, jobject);
};
extern "C" __declspec(dllexport) const AndroDosNdkBitmaps* AndroDosNdkBitmapFunctions();
