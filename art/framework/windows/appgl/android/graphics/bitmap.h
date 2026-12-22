// SPDX-License-Identifier: Apache-2.0
// Stand-in for hwui's apex header of this name, for the original GLUtils JNI
// (util.cpp): the pixels and format of a Java Bitmap, through the module's
// own AndroidBitmap functions (ndk_assets.cpp).
#pragma once
#include <jni.h>
#include <cstdint>
#include "ndk_assets.h"

#define ANDROID_BITMAP_FORMAT_NONE 0
#define ANDROID_BITMAP_FORMAT_RGBA_8888 1
#define ANDROID_BITMAP_FORMAT_RGB_565 4
#define ANDROID_BITMAP_FORMAT_RGBA_4444 7
#define ANDROID_BITMAP_FORMAT_A_8 8
#define ANDROID_BITMAP_FORMAT_RGBA_F16 9
#define ANDROID_BITMAP_FORMAT_RGBA_1010102 10
using AndroidBitmapInfo = AndroDosBitmapInfo;

namespace android::graphics {
class Bitmap {
public:
    Bitmap(JNIEnv* env, jobject bitmap) : mEnv(env), mBitmap(bitmap) {
        const auto* functions = AndroDosNdkBitmapFunctions();
        mValid = bitmap && functions->get_info(env, bitmap, &mInfo) == 0 && !env->ExceptionCheck();
        if (mValid && functions->lock_pixels(env, bitmap, &mPixels) != 0) mPixels = nullptr;
    }
    ~Bitmap() { if (mPixels) AndroDosNdkBitmapFunctions()->unlock_pixels(mEnv, mBitmap); }
    Bitmap(const Bitmap&) = delete;
    Bitmap& operator=(const Bitmap&) = delete;
    bool isValid() const { return mValid; }
    const void* getPixels() const { return mPixels; }
    AndroidBitmapInfo getInfo() const { return mInfo; }
private:
    JNIEnv* mEnv; jobject mBitmap; bool mValid = false; void* mPixels = nullptr; AndroidBitmapInfo mInfo{};
};
}  // namespace android::graphics
