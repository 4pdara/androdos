// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libandroid.so's fonts and surface textures and libjnigraphics.so, as real apps' native code
// calls them (Ndk.java).
#define _GNU_SOURCE
#include <stdbool.h>
#include <android/bitmap.h>
#include <android/data_space.h>
#include <android/font.h>
#include <android/font_matcher.h>
#include <android/hardware_buffer.h>
#include <android/imagedecoder.h>
#include <android/native_window_jni.h>
#include <android/surface_texture.h>
#include <android/surface_texture_jni.h>
#include <android/system_fonts.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "ndk.h"

CHECK(fonts) {
    (void)c;
    ASystemFontIterator* fonts=ASystemFontIterator_open();if(!fonts)FAIL("no iterator");
    int count=0,bold=0;
    for(AFont* f;(f=ASystemFontIterator_next(fonts));++count) {
        const char* path=AFont_getFontFilePath(f);const uint16_t weight=AFont_getWeight(f);
        if(access(path,R_OK))FAIL("cannot read %s",path);
        if(!weight || weight>1000 || AFont_getCollectionIndex(f)>20 || AFont_getAxisCount(f)>16)FAIL("%s: weight %u",path,weight);
        bold+=weight>=700;AFont_close(f);
    }
    ASystemFontIterator_close(fonts);
    if(count<5 || !bold)FAIL("%d fonts, %d bold",count,bold);
    AFontMatcher* m=AFontMatcher_create();AFontMatcher_setStyle(m,700,false);AFontMatcher_setLocales(m,"he-IL,en-US");
    static const uint16_t kMixed[]={'a','b','c',0x05D0,0x05D1},*kHebrew=kMixed+3;
    uint32_t run=0;AFont* latin=AFontMatcher_match(m,"sans-serif",kMixed,5,&run);
    if(!latin || run<3 || access(AFont_getFontFilePath(latin),R_OK) || AFont_getWeight(latin)<600)FAIL("Latin: a run of %u, weight %u",run,latin?AFont_getWeight(latin):0);
    AFont_close(latin);run=0;
    AFont* hebrew=AFontMatcher_match(m,"no such family",kHebrew,2,&run);
    if(!hebrew || run!=2 || access(AFont_getFontFilePath(hebrew),R_OK))FAIL("Hebrew: a run of %u",run);
    AFont_close(hebrew);AFontMatcher_destroy(m);return NULL;
}

struct bytes {uint8_t data[4096];size_t size;};
static bool keep(void* context,const void* data,size_t size) {
    struct bytes* to=context;if(to->size+size>sizeof to->data)return false;
    memcpy(to->data+to->size,data,size);to->size+=size;return true;
}
static bool refuse(void* context,const void* data,size_t size){(void)context;(void)data;(void)size;return false;}

// image: bitmap is 2x1 pixels, red and half-transparent blue.
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_image(JNIEnv* env,jclass c,jobject bitmap) {
    (void)c;
    // 3x2 pixels in rows of 16 bytes, to a PNG file and back.
    static const uint8_t kPixels[2][16]={{255,0,0,255, 0,255,0,255, 0,0,255,255},{0,0,0,255, 255,255,255,255, 10,20,30,255}};
    const AndroidBitmapInfo info={3,2,16,ANDROID_BITMAP_FORMAT_RGBA_8888,ANDROID_BITMAP_FLAGS_ALPHA_OPAQUE};
    struct bytes png={.size=0};
    int r=AndroidBitmap_compress(&info,ADATASPACE_SRGB,kPixels,ANDROID_BITMAP_COMPRESS_FORMAT_PNG,100,&png,keep);
    if(r || png.size<40 || memcmp(png.data+1,"PNG",3))FAIL("compress %d: %zu bytes",r,png.size);
    if(AndroidBitmap_compress(&info,ADATASPACE_SRGB,kPixels,ANDROID_BITMAP_COMPRESS_FORMAT_PNG,100,NULL,refuse)!=ANDROID_BITMAP_RESULT_JNI_EXCEPTION)FAIL("a writer that fails");
    if(AndroidBitmap_compress(&info,ADATASPACE_UNKNOWN,kPixels,ANDROID_BITMAP_COMPRESS_FORMAT_PNG,100,&png,keep)!=ANDROID_BITMAP_RESULT_BAD_PARAMETER)FAIL("no data space");
    AImageDecoder* d=NULL;uint8_t out[128];
    if((r=AImageDecoder_createFromBuffer(png.data,png.size,&d)) || !d)FAIL("createFromBuffer %d",r);
    const AImageDecoderHeaderInfo* h=AImageDecoder_getHeaderInfo(d);
    if(AImageDecoderHeaderInfo_getWidth(h)!=3 || AImageDecoderHeaderInfo_getHeight(h)!=2 || strcmp(AImageDecoderHeaderInfo_getMimeType(h),"image/png") ||
        AImageDecoderHeaderInfo_getAndroidBitmapFormat(h)!=ANDROID_BITMAP_FORMAT_RGBA_8888 || AImageDecoderHeaderInfo_getDataSpace(h)!=ADATASPACE_SRGB)
        FAIL("header %dx%d %s data space %d",AImageDecoderHeaderInfo_getWidth(h),AImageDecoderHeaderInfo_getHeight(h),AImageDecoderHeaderInfo_getMimeType(h),AImageDecoderHeaderInfo_getDataSpace(h));
    if(AImageDecoder_getMinimumStride(d)!=12 || AImageDecoder_isAnimated(d))FAIL("stride %zu",AImageDecoder_getMinimumStride(d));
    if(AImageDecoder_decodeImage(d,out,12,20)!=ANDROID_IMAGE_DECODER_BAD_PARAMETER)FAIL("a buffer that is too small");
    if((r=AImageDecoder_decodeImage(d,out,12,24)) || memcmp(out,kPixels[0],12) || memcmp(out+12,kPixels[1],12))FAIL("decode %d: %u %u %u %u",r,out[0],out[1],out[2],out[3]);
    AImageDecoder_delete(d);
    // From a file, only its last column, in another format.
    const int fd=memfd_create("png",0);if(fd<0 || write(fd,png.data,png.size)!=(ssize_t)png.size || lseek(fd,0,SEEK_SET))FAIL("file");
    if((r=AImageDecoder_createFromFd(fd,&d)))FAIL("createFromFd %d",r);
    const ARect column={2,0,3,2};
    if((r=AImageDecoder_setCrop(d,column)) || (r=AImageDecoder_setAndroidBitmapFormat(d,ANDROID_BITMAP_FORMAT_RGB_565)))FAIL("crop, format %d",r);
    uint16_t small[2]={0};if((r=AImageDecoder_decodeImage(d,small,2,4)) || small[0]!=0x001f)FAIL("decode of a column %d: %x",r,small[0]);
    AImageDecoder_delete(d);close(fd);
    int pipes[2];if(pipe(pipes) || AImageDecoder_createFromFd(pipes[0],&d)!=ANDROID_IMAGE_DECODER_BAD_PARAMETER)FAIL("a pipe is no file");
    close(pipes[0]);close(pipes[1]);
    static const char kText[]="this is not a picture, and it is longer than any header";
    if((r=AImageDecoder_createFromBuffer(kText,sizeof kText,&d))!=ANDROID_IMAGE_DECODER_UNSUPPORTED_FORMAT || d)FAIL("text: %d",r);
    // Two frames of one pixel, red for 100 ms and blue for 200 ms, for ever.
    static const uint8_t kGif[]={'G','I','F','8','9','a',1,0,1,0,0x80,0,0,255,0,0,0,0,255,
        0x21,0xff,0x0b,'N','E','T','S','C','A','P','E','2','.','0',3,1,0,0,0,
        0x21,0xf9,4,0,10,0,0,0,0x2c,0,0,0,0,1,0,1,0,0,2,2,0x44,1,0,0x21,0xf9,4,0,20,0,0,0,0x2c,0,0,0,0,1,0,1,0,0,2,2,0x4c,1,0,0x3b};
    if((r=AImageDecoder_createFromBuffer(kGif,sizeof kGif,&d)) || !AImageDecoder_isAnimated(d))FAIL("animated %d",r);
    AImageDecoderFrameInfo* frame=AImageDecoderFrameInfo_create();
    if(AImageDecoder_getRepeatCount(d)!=ANDROID_IMAGE_DECODER_INFINITE)FAIL("repeats %d",AImageDecoder_getRepeatCount(d));
    if((r=AImageDecoder_decodeImage(d,out,4,4)) || out[0]!=255 || out[2])FAIL("frame 0: %d",r);
    if((r=AImageDecoder_advanceFrame(d)) || (r=AImageDecoder_getFrameInfo(d,frame)) || AImageDecoderFrameInfo_getDuration(frame)!=200000000)FAIL("frame 1: %d %lld",r,(long long)AImageDecoderFrameInfo_getDuration(frame));
    const ARect rect=AImageDecoderFrameInfo_getFrameRect(frame);if(rect.right!=1 || rect.bottom!=1 || rect.left)FAIL("frame rectangle");
    if((r=AImageDecoder_decodeImage(d,out,4,4)) || out[0] || out[2]!=255)FAIL("frame 1: %d",r);
    if(AImageDecoder_advanceFrame(d)!=ANDROID_IMAGE_DECODER_FINISHED || AImageDecoder_rewind(d))FAIL("after the last frame");
    AImageDecoderFrameInfo_delete(frame);AImageDecoder_delete(d);
    if(strcmp(AImageDecoder_resultToString(ANDROID_IMAGE_DECODER_FINISHED),"ANDROID_IMAGE_DECODER_FINISHED"))FAIL("result name");
    // Java's bitmap.
    if(AndroidBitmap_getDataSpace(env,bitmap)!=ADATASPACE_SRGB)FAIL("bitmap's data space %d",AndroidBitmap_getDataSpace(env,bitmap));
    AHardwareBuffer* none=(AHardwareBuffer*)out;
    if(AndroidBitmap_getHardwareBuffer(env,bitmap,&none)!=ANDROID_BITMAP_RESULT_BAD_PARAMETER || none)FAIL("a bitmap in memory is no hardware buffer");
    return NULL;
}

JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_texture(JNIEnv* env,jclass c,jobject texture) {
    (void)c;
    ASurfaceTexture* st=ASurfaceTexture_fromSurfaceTexture(env,texture);if(!st)FAIL("fromSurfaceTexture");
    ANativeWindow* window=ASurfaceTexture_acquireANativeWindow(st);if(!window)FAIL("acquireANativeWindow");
    int r=ANativeWindow_setBuffersGeometry(window,4,3,AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM);ANativeWindow_Buffer b;
    if(r || (r=ANativeWindow_lock(window,&b,NULL)) || b.width!=4 || b.height!=3)FAIL("lock %d: %dx%d",r,b.width,b.height);
    memset(b.bits,0x80,(size_t)b.stride*4*3);
    if((r=ANativeWindow_unlockAndPost(window)))FAIL("post %d",r);
    if(ASurfaceTexture_updateTexImage(st)>=0)FAIL("updateTexImage without a GL context");
    float m[16];ASurfaceTexture_getTransformMatrix(st,m);if(m[0]!=1 || m[15]!=1 || ASurfaceTexture_getTimestamp(st))FAIL("matrix or time before the first image");
    const jobject surface=ANativeWindow_toSurface(env,window);if(!surface)FAIL("toSurface");
    const jclass type=(*env)->GetObjectClass(env,surface);
    if(!(*env)->CallBooleanMethod(env,surface,(*env)->GetMethodID(env,type,"isValid","()Z")))FAIL("Java's surface is not valid");
    ANativeWindow* again=ANativeWindow_fromSurface(env,surface);if(!again || ANativeWindow_getWidth(again)!=8 || ANativeWindow_getHeight(again)!=6 || ANativeWindow_getWidth(window)!=4)FAIL("the surface's window");
    // Engines compare the pointer to see whether a resized surface is still theirs.
    ANativeWindow* same=ANativeWindow_fromSurface(env,surface);if(same!=again)FAIL("one surface, two windows");
    ANativeWindow_release(same);
    ANativeWindow_release(again);(*env)->CallVoidMethod(env,surface,(*env)->GetMethodID(env,type,"release","()V"));
    ANativeWindow_release(window);ASurfaceTexture_release(st);return NULL;
}
