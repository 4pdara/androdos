// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
// libjnigraphics' API as libpdfclient uses it, over the resource provider's
// own functions (art/framework/windows/ndk_assets.h).
#include <jni.h>
#include <stdint.h>
enum { ANDROID_BITMAP_FORMAT_NONE = 0, ANDROID_BITMAP_FORMAT_RGBA_8888 = 1 };
typedef struct {
    uint32_t width, height, stride;
    int32_t format;
    uint32_t flags;
} AndroidBitmapInfo;
extern "C" int AndroidBitmap_getInfo(JNIEnv* env, jobject bitmap, AndroidBitmapInfo* info);
extern "C" int AndroidBitmap_lockPixels(JNIEnv* env, jobject bitmap, void** pixels);
extern "C" int AndroidBitmap_unlockPixels(JNIEnv* env, jobject bitmap);
