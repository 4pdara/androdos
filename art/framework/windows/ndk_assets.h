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
};
