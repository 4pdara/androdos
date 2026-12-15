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
#include <io.h>

namespace {
// AAsset_openFileDescriptor(64) (M3 round 5, WhatsApp's libsuperpack): the
// original function (androidfw Asset::openFileDescriptor) says whether the
// asset lies uncompressed in its APK and where. The descriptor it opens is
// this module's (the Windows C library's), which the app's C library does
// not know: it is closed here, and the engine's forwarder opens the APK by
// its guest name instead (art/windows/java/app_native.cpp).
int file_range64(void* asset, int64_t* start, int64_t* length) {
    off64_t s = 0, l = 0;
    const int fd = AAsset_openFileDescriptor64(static_cast<AAsset*>(asset), &s, &l);
    if (fd < 0) return -1;
    _close(fd);
    *start = s; *length = l;
    return 0;
}
}  // namespace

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
        &file_range64,
    };
    return &functions;
}

#if defined(ANDRODOS_JAVA_CANVAS)
// libjnigraphics.so (frameworks/base native/graphics/jni/bitmap.cpp over hwui's
// apex/android_bitmap.cpp on a device): AndroidBitmap_getInfo, _lockPixels and
// _unlockPixels with the same rules, over the original Bitmap JNI's
// GraphicsJNI (the app's Bitmap object to its hwui Bitmap). A locked bitmap
// keeps a reference until it is unlocked; unlocking notifies the pixel change
// of a mutable bitmap; a hardware bitmap has no pixels to lock.
#include "GraphicsJNI.h"
#include <hwui/Bitmap.h>
namespace {
constexpr int kBitmapSuccess=0,kBitmapBadParameter=-1,kBitmapJniException=-2,kBitmapAllocationFailed=-3;
int32_t bitmap_format(const SkImageInfo& info) {
    switch(info.colorType()) {
    case kN32_SkColorType:return 1;            // ANDROID_BITMAP_FORMAT_RGBA_8888
    case kRGB_565_SkColorType:return 4;        // RGB_565
    case kARGB_4444_SkColorType:return 7;      // RGBA_4444
    case kAlpha_8_SkColorType:return 8;        // A_8
    case kRGBA_F16_SkColorType:return 9;       // RGBA_F16
    case kRGBA_1010102_SkColorType:return 10;  // RGBA_1010102
    default:return 0;                          // NONE
    }
}
uint32_t bitmap_flags(const SkImageInfo& info,bool hardware) {
    uint32_t flags=info.alphaType()==kOpaque_SkAlphaType?1u:info.alphaType()==kUnpremul_SkAlphaType?2u:0u;
    if(hardware)flags|=1u<<31;  // ANDROID_BITMAP_FLAGS_IS_HARDWARE
    return flags;
}
int bitmap_get_info(JNIEnv* env,jobject object,AndroDosBitmapInfo* info) {
    if(!env || !object)return kBitmapBadParameter;
    if(info) {
        uint32_t row_bytes=0;bool hardware=false;
        const SkImageInfo image=GraphicsJNI::getBitmapInfo(env,object,&row_bytes,&hardware);
        info->width=static_cast<uint32_t>(image.width());info->height=static_cast<uint32_t>(image.height());info->stride=row_bytes;
        info->format=bitmap_format(image);info->flags=bitmap_flags(image,hardware);
    }
    return kBitmapSuccess;
}
int bitmap_lock_pixels(JNIEnv* env,jobject object,void** address) {
    if(!env || !object)return kBitmapBadParameter;
    android::Bitmap* bitmap=GraphicsJNI::getNativeBitmap(env,object);
    if(!bitmap)return kBitmapJniException;
    void* pixels=bitmap->isHardware()?nullptr:bitmap->pixels();
    if(!pixels)return kBitmapAllocationFailed;
    SkSafeRef(bitmap);  // held until unlockPixels
    if(address)*address=pixels;
    return kBitmapSuccess;
}
int bitmap_unlock_pixels(JNIEnv* env,jobject object) {
    if(!env || !object)return kBitmapBadParameter;
    android::Bitmap* bitmap=GraphicsJNI::getNativeBitmap(env,object);
    if(!bitmap)return kBitmapJniException;
    if(!bitmap->isImmutable())bitmap->notifyPixelsChanged();
    SkSafeUnref(bitmap);  // the reference lockPixels took
    return kBitmapSuccess;
}
}
extern "C" __declspec(dllexport) const AndroDosNdkBitmaps* AndroDosNdkBitmapFunctions() {
    static const AndroDosNdkBitmaps functions{sizeof(AndroDosNdkBitmaps),&bitmap_get_info,&bitmap_lock_pixels,&bitmap_unlock_pixels};
    return &functions;
}
#endif
