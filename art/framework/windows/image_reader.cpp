// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.media.ImageReader (art/framework/CAMERA-HOST.md): the natives of
// android_media_ImageReader.cpp over a queue of the compositor
// (framework_surface.cpp) whose frames come here instead of to a window. The
// app draws into the reader's Surface as into any other (Canvas, OpenGL ES, a
// video decoder), or the camera puts its pictures in (image_reader.h).
//
// Planes are as Android_getLockedImageInfo gives them for the buffers most
// phones have: YUV_420_888 is one Y plane and V, U in turn (pixel stride 2,
// row stride the width), YV12 three planes, RGBA one, JPEG one plane of
// exactly the file's bytes. A PRIVATE image has no planes.
//
// A reader keeps no more than its maxImages and one more. A camera's picture
// that does not fit is refused (the camera drops it, as one that finds no free
// buffer); another producer does not wait here, its oldest unread frame goes.
//
// getHardwareBuffer gives a buffer over the image's own pixels, with the
// reader's usage; it stays as it is after the image closes, when the reader
// takes other memory for its next picture. A PRIVATE image's is RGBA_8888, or
// the camera's YUV.
#include "image_reader.h"
#include "hardware_buffers.h"
#include "../../windows/java/framework_gpu.h"
#include "../../../engine/src/camera_frame.h"
#include <nativehelper/jni_macros.h>
#include <system/graphics.h>
#include <ui/PublicFormat.h>
#include <atomic>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

namespace {
constexpr jint kSuccess=0,kNoBuffers=1,kMaxImages=2;  // ACQUIRE_*

struct Picture {
    int width=0,height=0;int64_t time_ns=0;
    int format=0;  // of the bytes: the reader's, or for a PRIVATE image what it came as
    uint64_t usage=0;
    std::shared_ptr<std::vector<uint8_t>> bytes;
    AHardwareBuffer* buffer=nullptr;  // made when it is asked for
    bool detached=false;
    Picture()=default;
    Picture(const Picture&)=delete;
    ~Picture(){forget_buffer();}
    void forget_buffer(){if(buffer)AndroDosBuffers()->release(buffer);buffer=nullptr;}
};
struct Reader {
    std::mutex lock;
    AndroDosImageFormat format{};
    int most=1,held=0;bool closed=false;
    std::deque<std::unique_ptr<Picture>> waiting;
    std::vector<std::unique_ptr<Picture>> spare;  // their memory is used again
    jobject weak=nullptr;                         // WeakReference<ImageReader>
    void* queue=nullptr;                          // the reader's reference to its queue, until it closes
};
int post_nv21(JNIEnv*,Reader&,const uint8_t*,int,int,int64_t);
int post_jpeg(JNIEnv*,Reader&,const uint8_t*,size_t,int64_t);
struct ReaderRef final:AndroDosPictureTaker {
    std::shared_ptr<Reader> reader;
    explicit ReaderRef(std::shared_ptr<Reader> r):reader(std::move(r)) {}
    void format(AndroDosImageFormat* out) override {*out=reader->format;}
    int nv21(JNIEnv* env,const uint8_t* pixels,int width,int height,int64_t time_ns) override {return post_nv21(env,*reader,pixels,width,height,time_ns);}
    int jpeg(JNIEnv* env,const uint8_t* file,size_t size,int64_t time_ns) override {return post_jpeg(env,*reader,file,size,time_ns);}
};
// A queue's context (void*) is the taker, not the class that is one.
AndroDosPictureTaker* taker(void* context){return static_cast<AndroDosPictureTaker*>(context);}
thread_local int64_t picture_time=-1;

jfieldID reader_context=nullptr,image_buffer=nullptr,image_time=nullptr,image_dataspace=nullptr,image_transform=nullptr,image_scaling=nullptr;
jmethodID reader_post=nullptr,plane_ctor=nullptr;
jclass reader_class=nullptr,plane_class=nullptr;

void throw_new(JNIEnv* env,const char* type,const char* message) {
    if(jclass c=env->FindClass(type)){env->ThrowNew(c,message);env->DeleteLocalRef(c);}
}
const AndroDosNativeWindowBridge* window_bridge() {
    static const AndroDosNativeWindowBridge* bridge=[]()->const AndroDosNativeWindowBridge* {
        HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");
        using Get=const AndroDosNativeWindowBridge* (*)();
        auto get=vm?reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(vm,"AndroDosArtVmNativeWindowBridge"))):nullptr;
        return get?get():nullptr;
    }();
    return bridge;
}
bool yuv(int format){return format==HAL_PIXEL_FORMAT_YCbCr_420_888 || format==HAL_PIXEL_FORMAT_YCrCb_420_SP;}
bool opaque(int format){return format==HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED;}
int bytes_per_pixel(int format) {
    switch(format) {
        case HAL_PIXEL_FORMAT_RGBA_8888: case HAL_PIXEL_FORMAT_RGBX_8888: return 4;
        case HAL_PIXEL_FORMAT_RGB_888: return 3;
        case HAL_PIXEL_FORMAT_RGB_565: return 2;
        default: return 0;
    }
}

// ---- Producers.

// Where the next picture goes; null if there is no room. make fills it.
template<typename Make> int post(JNIEnv* env,Reader& reader,int format,int width,int height,int64_t time_ns,bool drop_oldest,Make make) {
    std::unique_ptr<Picture> picture;
    const auto full=[&]{return reader.held+static_cast<int>(reader.waiting.size())>reader.most;};
    {
        std::lock_guard<std::mutex> hold(reader.lock);
        if(reader.closed || (full() && !drop_oldest))return 0;
        if(!reader.spare.empty()){picture=std::move(reader.spare.back());reader.spare.pop_back();}
    }
    try {
        if(!picture)picture=std::make_unique<Picture>();
        picture->forget_buffer();
        picture->width=width;picture->height=height;picture->time_ns=time_ns;picture->format=format;picture->usage=reader.format.usage;picture->detached=false;
        // Memory that a buffer of the last picture still shows is not written into.
        if(!picture->bytes || picture->bytes.use_count()!=1)picture->bytes=std::make_shared<std::vector<uint8_t>>();
        else std::atomic_thread_fence(std::memory_order_acquire);
        make(*picture->bytes);
    } catch(const std::bad_alloc&){return 0;}
    jobject target=nullptr;
    {
        std::lock_guard<std::mutex> hold(reader.lock);
        if(reader.closed)return 0;
        while(full() && !reader.waiting.empty())reader.waiting.pop_front();
        if(full())return 0;  // the app holds every image
        reader.waiting.push_back(std::move(picture));
        target=env->NewLocalRef(reader.weak);
    }
    env->CallStaticVoidMethod(reader_class,reader_post,target);
    if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}
    env->DeleteLocalRef(target);
    return 1;
}
size_t yv12_stride(int width){return (static_cast<size_t>(width)+15)&~size_t{15};}
size_t yv12_chroma(int width){return (yv12_stride(width)/2+15)&~size_t{15};}
// 32-bit pixels, blue first in memory, as the reader's one plane.
void to_packed(const uint32_t* bgra,size_t count,int format,std::vector<uint8_t>& out) {
    out.resize(count*bytes_per_pixel(format));uint8_t* to=out.data();
    if(bytes_per_pixel(format)==4) {  // every frame of a Flutter app with a platform view: a loop the compiler vectorizes
        const uint32_t opaque=format==HAL_PIXEL_FORMAT_RGBX_8888?0xFF000000u:0;auto* pixels=reinterpret_cast<uint32_t*>(to);
        for(size_t i=0;i<count;++i){const uint32_t p=bgra[i];pixels[i]=(p&0xFF00FF00u)|((p&0xFF)<<16)|((p>>16)&0xFF)|opaque;}
        return;
    }
    for(size_t i=0;i<count;++i) {
        const uint32_t p=bgra[i],r=(p>>16)&255,g=(p>>8)&255,b=p&255;
        if(format==HAL_PIXEL_FORMAT_RGB_565){const uint32_t c=((r>>3)<<11)|((g>>2)<<5)|(b>>3);*to++=static_cast<uint8_t>(c);*to++=static_cast<uint8_t>(c>>8);continue;}
        *to++=static_cast<uint8_t>(r);*to++=static_cast<uint8_t>(g);*to++=static_cast<uint8_t>(b);
    }
}
bool convertible(int format,int width,int height) {
    return bytes_per_pixel(format) || ((yuv(format) || format==HAL_PIXEL_FORMAT_YV12) && width%2==0 && height%2==0 && width>=2 && height>=2);
}
// The compositor's side: a frame something drew into the reader's Surface.
int sink_picture(void* context,JNIEnv* env,const uint32_t* bgra,int width,int height,int64_t time_ns) {
    Reader& reader=*static_cast<ReaderRef*>(taker(context))->reader;const int hal=reader.format.hal_format,format=opaque(hal)?static_cast<int>(HAL_PIXEL_FORMAT_RGBA_8888):hal;
    time_ns=AndroDosPictureTime(time_ns);
    if(!convertible(format,width,height))return 0;
    return post(env,reader,format,width,height,time_ns,true,[&](std::vector<uint8_t>& out){AndroDosImageFromBgra(format,bgra,width,height,out);});
}
int post_nv21(JNIEnv* env,Reader& reader,const uint8_t* nv21,int width,int height,int64_t time_ns) {
    const int format=reader.format.hal_format;
    if(!opaque(format) && !yuv(format) && format!=HAL_PIXEL_FORMAT_YV12)return 0;
    const int kept=opaque(format)?static_cast<int>(HAL_PIXEL_FORMAT_YCbCr_420_888):format;
    return post(env,reader,kept,width,height,time_ns,false,[&](std::vector<uint8_t>& out) {
        if(yuv(kept))out.assign(nv21,nv21+androdos::camera::nv21_bytes(width,height));
        else AndroDosNv21ToYv12(nv21,width,height,out);
    });
}
int post_jpeg(JNIEnv* env,Reader& reader,const uint8_t* file,size_t size,int64_t time_ns) {
    if(reader.format.hal_format!=HAL_PIXEL_FORMAT_BLOB)return 0;
    return post(env,reader,HAL_PIXEL_FORMAT_BLOB,reader.format.width,reader.format.height,time_ns,false,[&](std::vector<uint8_t>& out){out.assign(file,file+size);});
}
void sink_release(void* context){delete taker(context);}
const AndroDosImageSink sink{sink_picture,sink_release};

// ---- android.media.ImageReader.

Reader* native_of(JNIEnv* env,jobject self) {
    auto* ref=reader_context?reinterpret_cast<ReaderRef*>(env->GetLongField(self,reader_context)):nullptr;return ref?ref->reader.get():nullptr;
}
Picture* picture_of(JNIEnv* env,jobject image) {
    return image && image_buffer?reinterpret_cast<Picture*>(env->GetLongField(image,image_buffer)):nullptr;
}
void class_init(JNIEnv* env,jclass type) {
    reader_context=env->GetFieldID(type,"mNativeContext","J");
    if(reader_context)reader_post=env->GetStaticMethodID(type,"postEventFromNative","(Ljava/lang/Object;)V");
    jclass image=reader_post?env->FindClass("android/media/ImageReader$SurfaceImage"):nullptr;if(!image)return;
    image_buffer=env->GetFieldID(image,"mNativeBuffer","J");
    if(image_buffer)image_time=env->GetFieldID(image,"mTimestamp","J");
    if(image_time)image_dataspace=env->GetFieldID(image,"mDataSpace","I");
    if(image_dataspace)image_transform=env->GetFieldID(image,"mTransform","I");
    if(image_transform)image_scaling=env->GetFieldID(image,"mScalingMode","I");
    env->DeleteLocalRef(image);
    jclass plane=image_scaling?env->FindClass("android/media/ImageReader$SurfaceImage$SurfacePlane"):nullptr;if(!plane)return;
    plane_ctor=env->GetMethodID(plane,"<init>","(Landroid/media/ImageReader$SurfaceImage;IILjava/nio/ByteBuffer;)V");
    if(plane_ctor){plane_class=static_cast<jclass>(env->NewGlobalRef(plane));reader_class=static_cast<jclass>(env->NewGlobalRef(type));}
    env->DeleteLocalRef(plane);
}
void init(JNIEnv* env,jobject self,jobject weak,jint width,jint height,jint most,jlong usage,jint format,jint dataspace) {
    const auto* bridge=window_bridge();
    if(!bridge || !reader_class){throw_new(env,"java/lang/RuntimeException","Failed to allocate native buffer consumer");return;}
    if(!opaque(format) && !yuv(format) && !bytes_per_pixel(format) && format!=HAL_PIXEL_FORMAT_YV12 && format!=HAL_PIXEL_FORMAT_BLOB) {
        throw_new(env,"java/lang/UnsupportedOperationException","This image format is not available on this device");return;
    }
    auto reader=std::make_shared<Reader>();
    reader->format={width,height,format,dataspace,static_cast<uint64_t>(usage)};reader->most=most;
    auto theirs=std::make_unique<ReaderRef>(reader),ours=std::make_unique<ReaderRef>(reader);
    reader->weak=env->NewGlobalRef(weak);
    reader->queue=reader->weak?bridge->image_create(&sink,static_cast<AndroDosPictureTaker*>(theirs.get()),width,height,format):nullptr;
    if(!reader->queue) {
        if(reader->weak)env->DeleteGlobalRef(reader->weak);
        throw_new(env,"java/lang/IllegalStateException","Failed to set buffer consumer default size");return;
    }
    theirs.release();
    env->SetLongField(self,reader_context,reinterpret_cast<jlong>(ours.release()));
}
void close(JNIEnv* env,jobject self) {
    auto* ref=reader_context?reinterpret_cast<ReaderRef*>(env->GetLongField(self,reader_context)):nullptr;if(!ref)return;
    env->SetLongField(self,reader_context,0);
    const std::shared_ptr<Reader> reader=ref->reader;delete ref;
    void* queue=nullptr;jobject weak=nullptr;
    {
        std::lock_guard<std::mutex> hold(reader->lock);
        reader->closed=true;reader->waiting.clear();reader->spare.clear();
        std::swap(queue,reader->queue);std::swap(weak,reader->weak);
    }
    if(weak)env->DeleteGlobalRef(weak);
    window_bridge()->texture_abandon(queue);window_bridge()->release(queue);
}
jobject get_surface(JNIEnv* env,jobject self) {
    Reader* reader=native_of(env,self);
    if(!reader){throw_new(env,"java/lang/RuntimeException","ImageReader is uninitialized");return nullptr;}
    return window_bridge()->queue_surface(env,reader->queue);
}
jint image_setup(JNIEnv* env,jobject self,jobject image) {
    Reader* reader=native_of(env,self);
    if(!reader){throw_new(env,"java/lang/IllegalStateException","ImageReader is not initialized or was already closed");return -1;}
    std::unique_ptr<Picture> picture;
    {
        std::lock_guard<std::mutex> hold(reader->lock);
        if(reader->held>=reader->most)return kMaxImages;
        if(reader->waiting.empty())return kNoBuffers;
        picture=std::move(reader->waiting.front());reader->waiting.pop_front();++reader->held;
    }
    env->SetLongField(image,image_time,picture->time_ns);
    env->SetIntField(image,image_dataspace,reader->format.dataspace);
    env->SetIntField(image,image_transform,0);
    env->SetIntField(image,image_scaling,0);  // NATIVE_WINDOW_SCALING_MODE_FREEZE, a queue's default
    env->SetLongField(image,image_buffer,reinterpret_cast<jlong>(picture.release()));
    return kSuccess;
}
void release_image(JNIEnv* env,jobject self,jobject image) {
    std::unique_ptr<Picture> picture(picture_of(env,image));if(!picture)return;
    env->SetLongField(image,image_buffer,0);
    Reader* reader=native_of(env,self);if(!reader)return;
    std::lock_guard<std::mutex> hold(reader->lock);
    if(picture->detached)return;
    --reader->held;
    if(!reader->closed && reader->spare.size()<2)reader->spare.push_back(std::move(picture));
}
jint detach_image(JNIEnv* env,jobject self,jobject image,jboolean) {
    Reader* reader=native_of(env,self);Picture* picture=picture_of(env,image);
    if(!reader || !picture) {
        throw_new(env,"java/lang/IllegalStateException",reader?"Image detach from ImageReader failed: buffer was already released":"ImageReader was already closed");
        return -1;
    }
    std::lock_guard<std::mutex> hold(reader->lock);
    if(!picture->detached){picture->detached=true;--reader->held;}
    return 0;
}
void discard_free_buffers(JNIEnv* env,jobject self) {
    if(Reader* reader=native_of(env,self)){std::lock_guard<std::mutex> hold(reader->lock);reader->spare.clear();}
}
// Planes of a GraphicBuffer: only the camera extensions ask, which no camera here has.
jobjectArray graphic_buffer_planes(JNIEnv* env,jclass,jint,jobject,jint,jint,jint,jint,jint,jint) {
    throw_new(env,"java/lang/UnsupportedOperationException","GraphicBuffer images are not available on this device");return nullptr;
}
void unlock_graphic_buffer(JNIEnv*,jclass,jobject) {}

// ---- android.media.ImageReader$SurfaceImage.

Picture* picture_or_throw(JNIEnv* env,jobject image) {
    Picture* picture=picture_of(env,image);
    if(!picture)throw_new(env,"java/lang/IllegalStateException","Image is not initialized");
    return picture;
}
jobjectArray create_planes(JNIEnv* env,jobject image,jint count,jint format,jlong) {
    Picture* picture=picture_or_throw(env,image);if(!picture)return nullptr;
    if(opaque(format) && count>0){throw_new(env,"java/lang/IllegalArgumentException","The image format is opaque: the number of planes must be 0");return nullptr;}
    jobjectArray planes=env->NewObjectArray(count,plane_class,nullptr);if(!planes || opaque(format))return planes;
    for(jint i=0;i<count;++i) {
        AndroDosImagePlaneAt at{};
        if(!AndroDosImagePlane(format,picture->width,picture->height,picture->bytes->size(),i,&at)){throw_new(env,"java/lang/IllegalStateException","The image has no such plane");return nullptr;}
        jobject buffer=env->NewDirectByteBuffer(picture->bytes->data()+at.start,static_cast<jlong>(at.size));if(!buffer)return nullptr;
        jobject plane=env->NewObject(plane_class,plane_ctor,image,static_cast<jint>(at.row),at.pixel,buffer);if(!plane)return nullptr;
        env->SetObjectArrayElement(planes,i,plane);env->DeleteLocalRef(plane);env->DeleteLocalRef(buffer);
    }
    return planes;
}
jint image_width(JNIEnv* env,jobject image){const Picture* p=picture_or_throw(env,image);return p?p->width:0;}
jint image_height(JNIEnv* env,jobject image){const Picture* p=picture_or_throw(env,image);return p?p->height:0;}
jint image_format(JNIEnv* env,jobject image,jint reader_format){return picture_or_throw(env,image)?reader_format:-1;}
jint image_fence(JNIEnv*,jobject){return -1;}
// The same buffer each time, in an object of its own; null when the image's format has none, as documented.
jobject image_hardware_buffer(JNIEnv* env,jobject image) {
    Picture* picture=picture_or_throw(env,image);if(!picture || !AndroDosBuffers())return nullptr;
    static std::mutex making;std::lock_guard<std::mutex> hold(making);
    if(!picture->buffer)picture->buffer=AndroDosImageBuffer(picture->format,picture->width,picture->height,picture->bytes,picture->usage);
    return picture->buffer?AndroDosBuffers()->to_java(env,picture->buffer):nullptr;
}

// ---- android.media.PublicFormatUtils, as android_media_PublicFormatUtils.cpp.
// The mapping is that of frameworks/native/libs/ui/PublicFormat.cpp. This
// library links libs/hostgraphics, whose functions of the same names return
// their argument: a JPEG reader would get a format no buffer has.

using android::PublicFormat;
// aidl android.hardware.graphics.common.Dataspace.
constexpr jint kUnknownSpace=0,kArbitrary=1,kDepth=0x1000,kDynamicDepth=0x1002,kHeif=0x1004,kJpegR=0x1005,kHeifUltraHdr=0x1006,kJfif=0x8C20000;
static_assert(kJfif==HAL_DATASPACE_V0_JFIF && kDepth==HAL_DATASPACE_DEPTH && kArbitrary==HAL_DATASPACE_ARBITRARY);

jint hal_format(JNIEnv*,jclass,jint format) {
    switch(static_cast<PublicFormat>(format)) {
        case PublicFormat::JPEG: case PublicFormat::DEPTH_POINT_CLOUD: case PublicFormat::DEPTH_JPEG:
        case PublicFormat::HEIC: case PublicFormat::HEIC_ULTRAHDR: case PublicFormat::JPEG_R: return HAL_PIXEL_FORMAT_BLOB;
        case PublicFormat::DEPTH16: return HAL_PIXEL_FORMAT_Y16;
        case PublicFormat::RAW_SENSOR: case PublicFormat::RAW_DEPTH: return HAL_PIXEL_FORMAT_RAW16;
        case PublicFormat::RAW_DEPTH10: return HAL_PIXEL_FORMAT_RAW10;
        default: return format;
    }
}
jint hal_dataspace(JNIEnv*,jclass,jint format) {
    switch(static_cast<PublicFormat>(format)) {
        case PublicFormat::JPEG: case PublicFormat::YUV_420_888: case PublicFormat::NV21: case PublicFormat::YV12: return kJfif;
        case PublicFormat::DEPTH_POINT_CLOUD: case PublicFormat::DEPTH16: case PublicFormat::RAW_DEPTH: case PublicFormat::RAW_DEPTH10: return kDepth;
        case PublicFormat::RAW_SENSOR: case PublicFormat::RAW_PRIVATE: case PublicFormat::RAW10: case PublicFormat::RAW12: return kArbitrary;
        case PublicFormat::DEPTH_JPEG: return kDynamicDepth;
        case PublicFormat::HEIC: return kHeif;
        case PublicFormat::HEIC_ULTRAHDR: return kHeifUltraHdr;
        case PublicFormat::JPEG_R: return kJpegR;
        default: return kUnknownSpace;
    }
}
jint public_format(JNIEnv*,jclass,jint format,jint dataspace) {
    const auto either=[&](PublicFormat depth,PublicFormat other){return static_cast<jint>(dataspace==kDepth?depth:other);};
    switch(format) {
        case HAL_PIXEL_FORMAT_RAW10: return either(PublicFormat::RAW_DEPTH10,PublicFormat::RAW10);
        case HAL_PIXEL_FORMAT_RAW16: return either(PublicFormat::RAW_DEPTH,PublicFormat::RAW_SENSOR);
        case HAL_PIXEL_FORMAT_Y16: return either(PublicFormat::DEPTH16,PublicFormat::Y16);
        case HAL_PIXEL_FORMAT_RGBA_8888: case HAL_PIXEL_FORMAT_RGBX_8888: case HAL_PIXEL_FORMAT_RGBA_FP16: case HAL_PIXEL_FORMAT_RGBA_1010102:
        case HAL_PIXEL_FORMAT_RGB_888: case HAL_PIXEL_FORMAT_RGB_565: case HAL_PIXEL_FORMAT_Y8: case HAL_PIXEL_FORMAT_RAW12:
        case HAL_PIXEL_FORMAT_YCbCr_420_888: case HAL_PIXEL_FORMAT_YV12: case HAL_PIXEL_FORMAT_YCBCR_P010: case HAL_PIXEL_FORMAT_RAW_OPAQUE:
        case HAL_PIXEL_FORMAT_YCbCr_422_SP: case HAL_PIXEL_FORMAT_YCrCb_420_SP: case HAL_PIXEL_FORMAT_YCbCr_422_I:
        case HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED: return format;  // the same number, some under another name
        case HAL_PIXEL_FORMAT_BLOB:
            switch(dataspace) {
                case kDepth: return static_cast<jint>(PublicFormat::DEPTH_POINT_CLOUD);
                case kHeif: return static_cast<jint>(PublicFormat::HEIC);
                case kDynamicDepth: return static_cast<jint>(PublicFormat::DEPTH_JPEG);
                case kJpegR: return static_cast<jint>(PublicFormat::JPEG_R);
                case kHeifUltraHdr: return static_cast<jint>(PublicFormat::HEIC_ULTRAHDR);
                default: return static_cast<jint>(PublicFormat::JPEG);
            }
        default: return static_cast<jint>(PublicFormat::UNKNOWN);
    }
}

const JNINativeMethod reader_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeClassInit","()V",class_init),
    MAKE_JNI_NATIVE_METHOD("nativeInit","(Ljava/lang/Object;IIIJII)V",init),
    MAKE_JNI_NATIVE_METHOD("nativeClose","()V",close),
    MAKE_JNI_NATIVE_METHOD("nativeReleaseImage","(Landroid/media/Image;)V",release_image),
    MAKE_JNI_NATIVE_METHOD("nativeImageSetup","(Landroid/media/Image;)I",image_setup),
    MAKE_JNI_NATIVE_METHOD("nativeGetSurface","()Landroid/view/Surface;",get_surface),
    MAKE_JNI_NATIVE_METHOD("nativeDetachImage","(Landroid/media/Image;Z)I",detach_image),
    MAKE_JNI_NATIVE_METHOD("nativeDiscardFreeBuffers","()V",discard_free_buffers),
    MAKE_JNI_NATIVE_METHOD("nativeCreateImagePlanes","(ILandroid/graphics/GraphicBuffer;IIIIII)[Landroid/media/ImageReader$ImagePlane;",graphic_buffer_planes),
    MAKE_JNI_NATIVE_METHOD("nativeUnlockGraphicBuffer","(Landroid/graphics/GraphicBuffer;)V",unlock_graphic_buffer),
};
const JNINativeMethod image_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeCreatePlanes","(IIJ)[Landroid/media/ImageReader$SurfaceImage$SurfacePlane;",create_planes),
    MAKE_JNI_NATIVE_METHOD("nativeGetWidth","()I",image_width),
    MAKE_JNI_NATIVE_METHOD("nativeGetHeight","()I",image_height),
    MAKE_JNI_NATIVE_METHOD("nativeGetFormat","(I)I",image_format),
    MAKE_JNI_NATIVE_METHOD("nativeGetFenceFd","()I",image_fence),
    MAKE_JNI_NATIVE_METHOD("nativeGetHardwareBuffer","()Landroid/hardware/HardwareBuffer;",image_hardware_buffer),
};
const JNINativeMethod format_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeGetHalFormat","(I)I",hal_format),
    MAKE_JNI_NATIVE_METHOD("nativeGetHalDataspace","(I)I",hal_dataspace),
    MAKE_JNI_NATIVE_METHOD("nativeGetPublicFormat","(II)I",public_format),
};
template<size_t N> bool bind(JNIEnv* env,const char* name,const JNINativeMethod (&methods)[N]) {
    jclass type=env->FindClass(name);if(!type)return false;
    const bool bound=env->RegisterNatives(type,methods,static_cast<jint>(N))==JNI_OK;
    env->DeleteLocalRef(type);return bound && !env->ExceptionCheck();
}
}  // namespace

bool AndroDosImageFromBgra(int format,const uint32_t* bgra,int width,int height,std::vector<uint8_t>& out) {
    if(!convertible(format,width,height))return false;
    if(bytes_per_pixel(format)){to_packed(bgra,static_cast<size_t>(width)*height,format,out);return true;}
    std::vector<uint8_t> converted;std::vector<uint8_t>& nv21=yuv(format)?out:converted;
    nv21.resize(androdos::camera::nv21_bytes(width,height));
    androdos::camera::bgrx_to_nv21(reinterpret_cast<const uint8_t*>(bgra),static_cast<ptrdiff_t>(width)*4,width,height,nv21.data(),width,height);
    if(!yuv(format))AndroDosNv21ToYv12(nv21.data(),width,height,out);
    return true;
}
AHardwareBuffer* AndroDosImageBuffer(int format,int width,int height,const std::shared_ptr<std::vector<uint8_t>>& bytes,uint64_t usage) {
    const auto* buffers=AndroDosBuffers();if(!buffers || !bytes || bytes->empty())return nullptr;
    const bool file=format==HAL_PIXEL_FORMAT_BLOB;
    if(file || bytes_per_pixel(format)) {
        auto* kept=new(std::nothrow) std::shared_ptr<std::vector<uint8_t>>(bytes);if(!kept)return nullptr;
        const uint32_t columns=file?static_cast<uint32_t>(bytes->size()):static_cast<uint32_t>(width);
        auto* buffer=buffers->wrap(columns,file?1:static_cast<uint32_t>(height),static_cast<uint32_t>(format),usage,columns,bytes->data(),
            [](void* context){delete static_cast<std::shared_ptr<std::vector<uint8_t>>*>(context);},kept);
        if(!buffer)delete kept;
        return buffer;
    }
    if(!yuv(format) && format!=HAL_PIXEL_FORMAT_YV12)return nullptr;
    auto* buffer=buffers->make(static_cast<uint32_t>(width),static_cast<uint32_t>(height),
        static_cast<uint32_t>(yuv(format)?static_cast<int>(HAL_PIXEL_FORMAT_YCbCr_420_888):format),usage);
    if(!buffer)return nullptr;
    AndroDosBufferView to;buffers->view(buffer,&to);
    for(int i=0;i<3;++i) {
        AndroDosImagePlaneAt at{};if(!AndroDosImagePlane(format,width,height,bytes->size(),i,&at)){buffers->release(buffer);return nullptr;}
        const uint8_t* source=bytes->data()+at.start;uint8_t* target=to.plane[i].data;const int columns=i?width/2:width,rows=i?height/2:height;
        for(int y=0;y<rows;++y,target+=to.plane[i].row,source+=at.row) {
            if(at.pixel==1 && to.plane[i].pixel==1){std::memcpy(target,source,static_cast<size_t>(columns));continue;}
            for(int x=0;x<columns;++x)target[static_cast<size_t>(x)*to.plane[i].pixel]=source[static_cast<size_t>(x)*at.pixel];
        }
    }
    return buffer;
}
bool AndroDosImagePlane(int format,int picture_width,int picture_height,size_t bytes,int i,AndroDosImagePlaneAt* out) {
    const size_t width=static_cast<size_t>(picture_width),height=static_cast<size_t>(picture_height);const bool planar=yuv(format) || format==HAL_PIXEL_FORMAT_YV12;
    size_t start=0,size=bytes,row=0;int pixel=0;
    if(opaque(format) || i<0 || i>=(planar?3:1))return false;
    if(yuv(format)) {  // Y, then U (Cb) and V (Cr): V comes first in memory
        row=width;pixel=i==0?1:2;start=i==0?0:width*height+(i==1?1:0);size=i==0?width*height:width*(height/2)-1;
    } else if(planar) {
        const size_t luma=yv12_stride(picture_width),chroma=yv12_chroma(picture_width);
        row=i==0?luma:chroma;pixel=1;size=i==0?luma*height:chroma*(height/2);start=i==0?0:luma*height+(i==1?size:0);
    } else if(bytes_per_pixel(format)){pixel=bytes_per_pixel(format);row=width*pixel;}
    if(start+size>bytes)return false;
    *out={start,size,row,pixel};return true;
}
void AndroDosNv21ToYv12(const uint8_t* nv21,int width,int height,std::vector<uint8_t>& out) {
    const size_t row=yv12_stride(width),half=yv12_chroma(width);
    out.assign(row*height+half*height,0);
    for(int y=0;y<height;++y)std::memcpy(&out[y*row],nv21+static_cast<size_t>(y)*width,width);
    const uint8_t* vu=nv21+static_cast<size_t>(width)*height;uint8_t *v=&out[row*height],*u=v+half*(height/2);
    for(int y=0;y<height/2;++y,vu+=width)for(int x=0;x<width/2;++x){v[y*half+x]=vu[2*x];u[y*half+x]=vu[2*x+1];}
}
void AndroDosSetPictureTime(int64_t time_ns){picture_time=time_ns;}
int64_t AndroDosPictureTime(int64_t arrived_ns){return picture_time>=0?picture_time:arrived_ns;}
void AndroDosImageFormatOf(void* context,AndroDosImageFormat* format){taker(context)->format(format);}
int AndroDosImagePostNv21(JNIEnv* env,void* context,const uint8_t* nv21,int width,int height,int64_t time_ns) {
    return androdos::camera::valid_size(width,height)?taker(context)->nv21(env,nv21,width,height,time_ns):0;
}
int AndroDosImagePostJpeg(JNIEnv* env,void* context,const uint8_t* file,size_t size,int64_t time_ns) {
    return size?taker(context)->jpeg(env,file,size,time_ns):0;
}
// Before the class is initialized: its static block loads libmedia_jni, whose
// own table has no ImageReader, and calls nativeClassInit.
bool AndroDosRegisterImageReader(JNIEnv* env) {
    return bind(env,"android/media/ImageReader",reader_methods) && bind(env,"android/media/ImageReader$SurfaceImage",image_methods) &&
        bind(env,"android/media/PublicFormatUtils",format_methods);
}
