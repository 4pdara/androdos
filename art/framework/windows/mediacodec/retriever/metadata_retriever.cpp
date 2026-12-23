// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.media.MediaMetadataRetriever in the app's process (art/framework/
// MEDIA-HOST.md, "MediaMetadataRetriever"). On Android its JNI drives
// libmedia's MediaMetadataRetriever client (mediametadataretriever.cpp), which
// asks the media.player service for a MetadataRetrieverClient
// (libmediaplayerservice); that makes a StagefrightMetadataRetriever, the only
// retriever there is, over the extractors and decoders. All of these but the
// service's client are the originals; this is the client.
#include <android/IDataSource.h>
#include <android/graphics/bitmap.h>
#include <binder/MemoryBase.h>
#include <binder/MemoryHeapBase.h>
#include <media/DataSource.h>
#include <media/IMediaHTTPService.h>
#include <media/IMediaMetadataRetriever.h>
#include <media/MediaMetadataRetrieverInterface.h>
#include <media/mediascanner.h>
#include <media/stagefright/InterfaceUtils.h>
#include <private/media/VideoFrame.h>
#include <utils/Log.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include "StagefrightMetadataRetriever.h"
#include "ndk_assets.h"

extern "C" void AndroDosMediaHostInit();
extern "C" int AndroDosMediaGuestDup(int fd);  // jni/guest_fd.cpp: an app descriptor as a C runtime one

namespace android {

// Calls are direct here: no transaction ever arrives (binder/IInterface.h).
status_t BnMediaMetadataRetriever::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }

// libmedia's MediaScanner.cpp has these; the rest of it walks directories for the media provider.
void MediaAlbumArt::init(MediaAlbumArt* instance, int32_t size, const void* data) {
    instance->mSize = size;
    std::memcpy(&instance->mData[0], data, size);
}
MediaAlbumArt* MediaAlbumArt::fromData(int32_t size, const void* data) {
    auto* art = static_cast<MediaAlbumArt*>(std::malloc(sizeof(MediaAlbumArt) + size));
    if (art) init(art, size, data);
    return art;
}
MediaAlbumArt* MediaAlbumArt::clone() { return fromData(size(), data()); }

namespace {
// MetadataRetrieverClient.cpp's role and rules. One picture at a time in the
// whole process, as in the service.
class RetrieverClient : public BnMediaMetadataRetriever {
public:
    void disconnect() override {
        Mutex::Autolock lock(mLock);
        mRetriever.clear();
        mAlbumArt.clear();
    }
    status_t setDataSource(const sp<IMediaHTTPService>& service, const char* url,
                           const KeyedVector<String8, String8>* headers) override {
        if (!url) return UNKNOWN_ERROR;
        return open([&](StagefrightMetadataRetriever& r) { return r.setDataSource(service, url, headers); });
    }
    status_t setDataSource(int guest, int64_t offset, int64_t length) override {
        const int fd = AndroDosMediaGuestDup(guest);
        if (fd < 0) return BAD_VALUE;
        struct stat64 file {};
        status_t result = BAD_VALUE;
        if (fstat64(fd, &file) == 0 && offset < file.st_size) {
            if (length > file.st_size - offset) length = file.st_size - offset;
            result = open([&](StagefrightMetadataRetriever& r) { return r.setDataSource(fd, offset, length); });
        }
        close(fd);  // the source has its own copy
        return result;
    }
    status_t setDataSource(const sp<IDataSource>& source, const char* mime) override {
        sp<DataSource> data = CreateDataSourceFromIDataSource(source);
        return open([&](StagefrightMetadataRetriever& r) { return r.setDataSource(data, mime); });
    }
    sp<IMemory> getFrameAtTime(int64_t timeUs, int option, int colorFormat, bool metaOnly) override {
        return picture([&](StagefrightMetadataRetriever& r) { return r.getFrameAtTime(timeUs, option, colorFormat, metaOnly); });
    }
    sp<IMemory> getImageAtIndex(int index, int colorFormat, bool metaOnly, bool thumbnail) override {
        return picture([&](StagefrightMetadataRetriever& r) { return r.getImageAtIndex(index, colorFormat, metaOnly, thumbnail); });
    }
    sp<IMemory> getImageRectAtIndex(int index, int colorFormat, int left, int top, int right, int bottom) override {
        return picture([&](StagefrightMetadataRetriever& r) { return r.getImageRectAtIndex(index, colorFormat, left, top, right, bottom); });
    }
    sp<IMemory> getFrameAtIndex(int index, int colorFormat, bool metaOnly) override {
        return picture([&](StagefrightMetadataRetriever& r) { return r.getFrameAtIndex(index, colorFormat, metaOnly); });
    }
    sp<IMemory> extractAlbumArt() override {
        Mutex::Autolock lock(mLock);
        mAlbumArt.clear();
        MediaAlbumArt* art = mRetriever != nullptr ? mRetriever->extractAlbumArt() : nullptr;
        if (!art) return nullptr;
        const size_t size = sizeof(MediaAlbumArt) + art->size();
        sp<MemoryHeapBase> heap = new MemoryHeapBase(size, 0, "MetadataRetrieverClient");
        if (heap->getBase()) {
            mAlbumArt = new MemoryBase(heap, 0, size);
            MediaAlbumArt::init(static_cast<MediaAlbumArt*>(heap->getBase()), art->size(), art->data());
        }
        delete art;
        return mAlbumArt;
    }
    const char* extractMetadata(int key) override {
        Mutex::Autolock lock(mLock);
        return mRetriever != nullptr ? mRetriever->extractMetadata(key) : nullptr;
    }

private:
    template <typename Set>
    status_t open(Set set) {
        AndroDosMediaHostInit();
        Mutex::Autolock lock(mLock);
        sp<StagefrightMetadataRetriever> retriever = new StagefrightMetadataRetriever;
        const status_t result = set(*retriever);
        if (result == NO_ERROR) mRetriever = retriever;
        return result;
    }
    template <typename Get>
    sp<IMemory> picture(Get get) {
        static Mutex one;
        Mutex::Autolock lock(mLock);
        Mutex::Autolock alone(one);
        return mRetriever != nullptr ? get(*mRetriever) : nullptr;
    }
    Mutex mLock;
    sp<StagefrightMetadataRetriever> mRetriever;
    sp<IMemory> mAlbumArt;  // the last one, while the app reads it
};
}  // namespace
sp<IMediaMetadataRetriever> AndroDosCreateMetadataRetriever() { return new RetrieverClient; }

namespace graphics {
Bitmap::Bitmap(JNIEnv* env, jobject bitmap) : mEnv(env), mBitmap(bitmap) {
    if (AndroDosNdkBitmapFunctions()->lock_pixels(env, bitmap, &mPixels) != 0) mPixels = nullptr;
}
Bitmap::~Bitmap() {
    if (mPixels) AndroDosNdkBitmapFunctions()->unlock_pixels(mEnv, mBitmap);
}
}  // namespace graphics
}  // namespace android

// Bitmap.Config by its native number (Bitmap.Config.nativeInt, which is
// SkColorType's legacy numbering in GraphicsJNI).
namespace {
struct Config {
    jint number;
    AndroidBitmapFormat format;
};
constexpr Config kConfigs[] = {{1, ANDROID_BITMAP_FORMAT_A_8}, {3, ANDROID_BITMAP_FORMAT_RGB_565}, {5, ANDROID_BITMAP_FORMAT_RGBA_8888},
                               {6, ANDROID_BITMAP_FORMAT_RGBA_F16}, {8, ANDROID_BITMAP_FORMAT_RGBA_1010102}};
}  // namespace
AndroidBitmapFormat ABitmapConfig_getFormatFromConfig(JNIEnv* env, jobject config) {
    if (!config) return ANDROID_BITMAP_FORMAT_NONE;
    jclass type = env->GetObjectClass(config);
    jfieldID field = env->GetFieldID(type, "nativeInt", "I");
    env->DeleteLocalRef(type);
    const jint number = field ? env->GetIntField(config, field) : 0;
    for (const Config& c : kConfigs) {
        if (c.number == number) return c.format;
    }
    return ANDROID_BITMAP_FORMAT_NONE;
}
jobject ABitmapConfig_getConfigFromFormat(JNIEnv* env, AndroidBitmapFormat format) {
    jint number = 0;
    for (const Config& c : kConfigs) {
        if (c.format == format) number = c.number;
    }
    jclass type = env->FindClass("android/graphics/Bitmap$Config");
    jmethodID make = type ? env->GetStaticMethodID(type, "nativeToConfig", "(I)Landroid/graphics/Bitmap$Config;") : nullptr;
    jobject config = make ? env->CallStaticObjectMethod(type, make, number) : nullptr;
    env->DeleteLocalRef(type);
    return config;
}
