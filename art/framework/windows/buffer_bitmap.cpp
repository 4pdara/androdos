// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.graphics.Bitmap and hardware buffers (art/framework/GPU-HOST.md,
// "Hardware buffers"), for the original Bitmap JNI: Bitmap.wrapHardwareBuffer
// is a bitmap whose pixels are the buffer's own memory, held as long as
// anything draws it. There are no GPU-memory bitmaps here: that is also what one
// asked for as Config.HARDWARE is, so it draws on any canvas, and getConfig
// answers the pixels' format. HWUI uploads it as any other bitmap, keyed by its
// generation, which each new bitmap has of its own.
#include "hardware_buffers.h"
#include <SkColorSpace.h>
#include <SkImageInfo.h>
#include <SkPixelRef.h>
#include <hwui/Bitmap.h>
#include <mutex>
#include <unordered_set>
#include <utility>

namespace {
class BufferPixels;
struct Shown {std::mutex lock;std::unordered_set<BufferPixels*> all;};
Shown& shown(){static auto* s=new Shown;return *s;}  // never destroyed: threads may outlive exit handlers
// Pixels of a buffer, or made from one of a format Skia does not draw, with a reference to the buffer.
class BufferPixels final : public SkPixelRef {
public:
    BufferPixels(AHardwareBuffer* held,std::vector<uint32_t>&& made,int width,int height,void* pixels,size_t row)
            :SkPixelRef(width,height,pixels,row),mBuffer(held),mMade(std::move(made)) {
        std::lock_guard<std::mutex> hold(shown().lock);shown().all.insert(this);
    }
    ~BufferPixels() override {
        {std::lock_guard<std::mutex> hold(shown().lock);shown().all.erase(this);}
        AndroDosBuffers()->release(mBuffer);
    }
    AHardwareBuffer* buffer() const {return mBuffer;}
private:
    AHardwareBuffer* mBuffer;std::vector<uint32_t> mMade;
};
struct Kind {uint32_t format;SkColorType color;SkAlphaType alpha;};
constexpr Kind kKinds[]={  // utils/Color.cpp's createImageInfo; a colour type's first line is the format of its bitmaps
    {1,kRGBA_8888_SkColorType,kPremul_SkAlphaType},{2,kRGBA_8888_SkColorType,kOpaque_SkAlphaType},{4,kRGB_565_SkColorType,kOpaque_SkAlphaType},
    {0x16,kRGBA_F16_SkColorType,kPremul_SkAlphaType},{0x2b,kRGBA_1010102_SkColorType,kPremul_SkAlphaType},{0x38,kAlpha_8_SkColorType,kPremul_SkAlphaType},
};
}

// Null for a buffer without a picture (a file, layers), or without memory for it.
sk_sp<android::Bitmap> AndroDosBitmapOfBuffer(JNIEnv* env,jobject object,sk_sp<SkColorSpace> space) {
    const auto* buffers=AndroDosBuffers();AHardwareBuffer* buffer=buffers?buffers->from_java(env,object):nullptr;if(!buffer)return nullptr;
    AndroDosBufferView v;buffers->view(buffer,&v);
    const int width=static_cast<int>(v.width),height=static_cast<int>(v.height);
    SkImageInfo info;void* pixels=nullptr;size_t row=0;std::vector<uint32_t> made;
    if(v.layers==1) {
        for(const auto& kind:kKinds)if(kind.format==v.format) {
            info=SkImageInfo::Make(width,height,kind.color,kind.alpha,space);pixels=v.plane[0].data;row=v.plane[0].row;
        }
        uint32_t stride=0;
        if(!pixels && AndroDosBufferPixels(v,made,&stride)) {  // YUV, RGB_888
            info=SkImageInfo::Make(width,height,kRGBA_8888_SkColorType,kOpaque_SkAlphaType,space);pixels=made.data();row=size_t{stride}*4;
        }
    }
    if(!pixels || !info.validRowBytes(row)){buffers->release(buffer);return nullptr;}
    const auto reference=sk_make_sp<BufferPixels>(buffer,std::move(made),width,height,pixels,row);
    sk_sp<android::Bitmap> bitmap=android::Bitmap::createFrom(info,*reference);
    bitmap->setImmutable();
    return bitmap;
}
// What a bitmap asked for as Config.HARDWARE is (HWUI's allocateHardwareBitmap): a copy that nobody
// changes, with its buffer. As it is when a buffer has no such format.
sk_sp<android::Bitmap> AndroDosHardwareBitmap(sk_sp<android::Bitmap> copy) {
    const auto* buffers=AndroDosBuffers();const auto& info=copy->info();const size_t pixel=static_cast<size_t>(info.bytesPerPixel());
    if(!buffers || !pixel || copy->rowBytes()%pixel)return copy;
    for(const auto& kind:kKinds)if(kind.color==info.colorType() && (kind.alpha==info.alphaType() || kind.alpha==kPremul_SkAlphaType)) {
        auto* buffer=buffers->wrap(static_cast<uint32_t>(info.width()),static_cast<uint32_t>(info.height()),kind.format,kAndroDosGpuSampled,
            static_cast<uint32_t>(copy->rowBytes()/pixel),copy->pixels(),[](void* context){static_cast<android::Bitmap*>(context)->unref();},copy.get());
        if(!buffer)return copy;
        auto* memory=copy.release();  // the buffer's now
        const auto reference=sk_make_sp<BufferPixels>(buffer,std::vector<uint32_t>(),info.width(),info.height(),memory->pixels(),memory->rowBytes());
        sk_sp<android::Bitmap> bitmap=android::Bitmap::createFrom(memory->info(),*reference);
        bitmap->setImmutable();
        return bitmap;
    }
    return copy;
}
AHardwareBuffer* AndroDosBufferOfBitmap(android::Bitmap& bitmap) {
    std::lock_guard<std::mutex> hold(shown().lock);
    if(bitmap.pixels())for(const auto* pixels:shown().all)if(pixels->pixels()==bitmap.pixels())return AndroDosBuffers()->hold(pixels->buffer());
    return nullptr;
}
jobject AndroDosJavaBufferOfBitmap(JNIEnv* env,android::Bitmap& bitmap) {
    AHardwareBuffer* buffer=AndroDosBufferOfBitmap(bitmap);if(!buffer)return nullptr;
    jobject object=AndroDosBuffers()->to_java(env,buffer);AndroDosBuffers()->release(buffer);return object;
}
