// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the part of libhwui's bitmap API (libs/hwui/apex
// android/graphics/bitmap.h) that MediaMetadataRetriever's JNI uses, over the
// bitmap functions of the same module (metadata_retriever.cpp).
#pragma once
#include <android/bitmap.h>
#include <jni.h>

AndroidBitmapFormat ABitmapConfig_getFormatFromConfig(JNIEnv* env, jobject config);
jobject ABitmapConfig_getConfigFromFormat(JNIEnv* env, AndroidBitmapFormat format);

namespace android::graphics {
// A Java Bitmap whose pixels stay in place while this lives.
class Bitmap {
public:
    Bitmap(JNIEnv* env, jobject bitmap);
    ~Bitmap();
    Bitmap(const Bitmap&) = delete;
    Bitmap& operator=(const Bitmap&) = delete;
    void* getPixels() const { return mPixels; }

private:
    JNIEnv* mEnv;
    jobject mBitmap;
    void* mPixels = nullptr;
};
}  // namespace android::graphics
