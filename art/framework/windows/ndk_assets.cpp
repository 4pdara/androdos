// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The NDK asset API of libandroid.so (AAssetManager_*, AAssetDir_*, AAsset_*)
// for apps' ELF libraries: the original frameworks/base
// native/android/asset_manager.cpp is compiled into this module, beside the
// original AssetManager JNI it reads (gAssetManagerOffsets,
// AssetManagerForNdkAssetManager) and the androidfw AssetManager2 it opens
// assets with. Its functions use the Windows convention; the engine's ELF
// loader binds an app library's libandroid.so imports to System V forwarders
// that call them through this table (art/windows/java/app_native.cpp,
// "libandroid.so"). Lengths and offsets are the 64-bit variants (Android
// x86_64's off_t is 64-bit).
#include <jni.h>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include "ndk_assets.h"

extern "C" __declspec(dllexport) const AndroDosNdkAssets* AndroDosNdkAssetFunctions() {
    static const AndroDosNdkAssets functions{
        sizeof(AndroDosNdkAssets),
        reinterpret_cast<void* (*)(JNIEnv*, jobject)>(&AAssetManager_fromJava),
        reinterpret_cast<void* (*)(void*, const char*, int)>(&AAssetManager_open),
        reinterpret_cast<void* (*)(void*, const char*)>(&AAssetManager_openDir),
        reinterpret_cast<const char* (*)(void*)>(&AAssetDir_getNextFileName),
        reinterpret_cast<void (*)(void*)>(&AAssetDir_rewind),
        reinterpret_cast<void (*)(void*)>(&AAssetDir_close),
        reinterpret_cast<int (*)(void*, void*, size_t)>(&AAsset_read),
        reinterpret_cast<int64_t (*)(void*, int64_t, int)>(&AAsset_seek64),
        reinterpret_cast<void (*)(void*)>(&AAsset_close),
        reinterpret_cast<const void* (*)(void*)>(&AAsset_getBuffer),
        reinterpret_cast<int64_t (*)(void*)>(&AAsset_getLength64),
        reinterpret_cast<int64_t (*)(void*)>(&AAsset_getRemainingLength64),
        reinterpret_cast<int (*)(void*)>(&AAsset_isAllocated),
    };
    return &functions;
}
