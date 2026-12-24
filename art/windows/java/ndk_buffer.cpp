// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Hardware buffers for the processor: libandroid.so's AHardwareBuffer_* and
// android.hardware.HardwareBuffer's natives (frameworks/native
// AHardwareBuffer.cpp and core/jni android_hardware_HardwareBuffer.cpp). A
// buffer is a memory file, as gralloc's is a dma-buf, so its descriptor goes
// over a Unix socket. An app cannot allocate one for the GPU, the compositor,
// the video encoder or a sensor: they do not follow what the processor writes
// into the memory later, nor write into it. The engine makes buffers whose
// pixels are complete with any usage (framework_buffer.h): a picture of an
// ImageReader, a bitmap; those lie in the engine's own memory, and a socket
// gets a copy. A fence is never pending: one that is passed is closed.
#include "app_native.h"
#include "bionic_runtime.hpp"
#include "ndk_symbols.h"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <unordered_set>
#include <nativehelper/jni_macros.h>
#include "framework_buffer.h"
#include "framework_parcel.h"
#define SYSV __attribute__((sysv_abi))

struct AHardwareBuffer {
    std::atomic<int> refs{1};
    uint32_t width=0,height=0,layers=0,format=0,stride=0,rows=0,pixel=0;uint64_t usage=0,id=0,bytes=0;
    int fd=-1;unsigned char* data=nullptr;             // a memory file, mapped,
    void (*drop)(void*)=nullptr;void* context=nullptr;  // or pixels of the engine's, given back with drop
    AHardwareBuffer();
    ~AHardwareBuffer();
};
namespace {
constexpr int kBadValue=-22,kNoMemory=-12,kInvalidOperation=-38;  // utils/Errors.h, as Linux numbers
constexpr int64_t kSysClose=3,kSysMmap=9,kSysMunmap=11,kSysSendmsg=46,kSysRecvmsg=47;
constexpr uint64_t kCpu=0xff,kProtected=1ull<<14;
constexpr uint32_t kBlob=0x21,kYuv420=0x23,kP010=0x36,kYv12=0x32315659;
struct Desc {uint32_t width,height,layers,format;uint64_t usage;uint32_t stride,rfu0;uint64_t rfu1;};
struct Plane {void* data;uint32_t pixel_stride,row_stride;};
struct Planes {uint32_t count;Plane planes[4];};

// Bytes a pixel (of the first plane), or 0 for a format no buffer here has.
uint32_t pixel_bytes(uint32_t format) {
    switch(format) {
    case 1:case 2:case 5:case 0x2b:case 0x31:case 0x32:case 0x33:case 0x3a:return 4;
    case 3:return 3;
    case 4:case 0x30:case 0x39:case kP010:return 2;
    case 0x16:case 0x34:case 0x3b:return 8;
    case kBlob:case 0x35:case 0x38:case kYuv420:case kYv12:return 1;
    default:return 0;
    }
}
bool is_yuv(uint32_t format){return format==kYuv420 || format==kYv12 || format==kP010;}
// AHardwareBuffer_isValidDescription, for the formats above.
bool valid(const Desc& d) {
    if(!d.width || !d.height || !d.layers || d.rfu0 || d.rfu1)return false;
    if(d.format==kBlob?d.height!=1 || d.layers!=1:is_yuv(d.format) && d.layers!=1)return false;
    return !((d.usage&kCpu) && (d.usage&kProtected));
}
// The rows and bytes of the whole buffer. A row is a multiple of 64 bytes, as graphics memory's;
// a blob is its length. False when it is too large.
bool layout(AHardwareBuffer& b) {
    b.pixel=pixel_bytes(b.format);
    const uint64_t unit=64/(b.pixel==3?1:b.pixel);  // pixels; for 3-byte pixels 64 pixels are 3 cache lines
    const uint64_t stride=b.format==kBlob?b.width:(uint64_t{b.width}+unit-1)/unit*unit;
    const uint64_t rows=is_yuv(b.format)?uint64_t{b.height}+(uint64_t{b.height}+1)/2:b.height;
    if(stride>0x7fffffff || stride*b.pixel>0x7fffffff || rows*(stride*b.pixel)>(1ull<<31) || rows*(stride*b.pixel)*b.layers>(1ull<<31))return false;
    b.stride=static_cast<uint32_t>(stride);b.rows=static_cast<uint32_t>(rows);b.bytes=rows*stride*b.pixel*b.layers;return true;
}
bool map(AHardwareBuffer& b) {
    const int64_t at=adr_bionic::host_syscall(kSysMmap,0,static_cast<int64_t>(b.bytes),3,1,b.fd,0);  // PROT_READ|PROT_WRITE, MAP_SHARED
    if(at<0 && at>-4096)return false;
    b.data=reinterpret_cast<unsigned char*>(at);return true;
}
uint64_t next_id(){static std::atomic<uint32_t> last{0};return uint64_t{GetCurrentProcessId()}<<32|++last;}
// Every buffer there is: a pointer an app gives to EGL may be anything.
struct Living {std::mutex lock;std::unordered_set<const void*> buffers;};
Living& living(){static auto* all=new Living;return *all;}  // never destroyed: threads may outlive exit handlers
int make(const Desc& d,AHardwareBuffer** out,bool any_usage=false) {
    if(!valid(d))return kBadValue;
    if(!pixel_bytes(d.format) || (!any_usage && (d.usage&~kCpu)))return kInvalidOperation;
    std::unique_ptr<AHardwareBuffer> b(new(std::nothrow) AHardwareBuffer);if(!b)return kNoMemory;
    b->width=d.width;b->height=d.height;b->layers=d.layers;b->format=d.format;b->usage=d.usage;b->id=next_id();
    if(!layout(*b))return kNoMemory;
    const int64_t fd=adr_bionic::memory_create(b->bytes);if(fd<0)return kNoMemory;
    b->fd=static_cast<int>(fd);if(!map(*b))return kNoMemory;
    *out=b.release();return 0;
}
}
AHardwareBuffer::AHardwareBuffer(){auto& all=living();std::lock_guard<std::mutex> hold(all.lock);all.buffers.insert(this);}
AHardwareBuffer::~AHardwareBuffer() {
    {auto& all=living();std::lock_guard<std::mutex> hold(all.lock);all.buffers.erase(this);}
    if(drop){drop(context);return;}
    if(data)adr_bionic::host_syscall(kSysMunmap,reinterpret_cast<int64_t>(data),static_cast<int64_t>(bytes));
    if(fd>=0)adr_bionic::host_syscall(kSysClose,fd);
}
namespace {
void close_fence(int fence){if(fence>=0)adr_bionic::host_syscall(kSysClose,fence);}
SYSV int buffer_allocate(const Desc* d,AHardwareBuffer** out){return d && out?make(*d,out):kBadValue;}
SYSV int buffer_supported(const Desc* d){return d && valid(*d) && pixel_bytes(d->format) && !(d->usage&~kCpu);}
SYSV void buffer_acquire(AHardwareBuffer* b){if(b)b->refs.fetch_add(1);}
SYSV void buffer_release(AHardwareBuffer* b){if(b && b->refs.fetch_sub(1)==1)delete b;}
SYSV void buffer_describe(const AHardwareBuffer* b,Desc* out){if(b && out)*out={b->width,b->height,b->layers,b->format,b->usage,b->stride,0,0};}
SYSV int buffer_id(const AHardwareBuffer* b,uint64_t* id){if(!b || !id)return kBadValue;*id=b->id;return 0;}
// The usage of a lock must name the processor only, and be one the buffer was made for.
int lock_check(const AHardwareBuffer* b,uint64_t usage,bool planes) {
    if(!b || !usage || (usage&~kCpu))return kBadValue;
    if(!planes && b->layers>1)return kInvalidOperation;
    if(((usage&0xf) && !(b->usage&0xf)) || ((usage&0xf0) && !(b->usage&0xf0)))return kBadValue;
    return 0;
}
SYSV int buffer_lock_info(AHardwareBuffer* b,uint64_t usage,int32_t fence,const void*,void** address,int32_t* pixel,int32_t* row) {
    if(pixel)*pixel=-1;
    if(row)*row=-1;
    if(const int r=lock_check(b,usage,false))return r;
    if(!address)return kBadValue;
    close_fence(fence);*address=b->data;
    if(pixel)*pixel=static_cast<int32_t>(b->pixel);
    if(row)*row=static_cast<int32_t>(b->stride*b->pixel);
    return 0;
}
SYSV int buffer_lock(AHardwareBuffer* b,uint64_t usage,int32_t fence,const void* rect,void** address){return buffer_lock_info(b,usage,fence,rect,address,nullptr,nullptr);}
void planes_of(const AHardwareBuffer* b,Planes* out) {
    *out={};
    const uint32_t row=b->stride*b->pixel;unsigned char* chroma=b->data+uint64_t{row}*b->height;
    out->count=1;out->planes[0]={b->data,b->pixel,row};
    if(!is_yuv(b->format))return;
    out->count=3;
    if(b->format==kYv12) {  // Y, then V and U with half rows
        out->planes[2]={chroma,1,row/2};out->planes[1]={chroma+uint64_t{row/2}*((b->height+1)/2),1,row/2};
    } else {out->planes[1]={chroma,2*b->pixel,row};out->planes[2]={chroma+b->pixel,2*b->pixel,row};}
}
SYSV int buffer_lock_planes(AHardwareBuffer* b,uint64_t usage,int32_t fence,const void*,Planes* out) {
    if(!out)return kBadValue;
    *out={};
    if(const int r=lock_check(b,usage,true))return r;
    close_fence(fence);planes_of(b,out);return 0;
}
SYSV int buffer_unlock(AHardwareBuffer* b,int32_t* fence){if(!b)return kBadValue;if(fence)*fence=-1;return 0;}

// The message: what describes the buffer, with its descriptor (SCM_RIGHTS).
struct Iovec {void* base;uint64_t length;};
struct Msghdr {void* name;uint32_t name_length;Iovec* iov;uint64_t iov_length;void* control;uint64_t control_length;int flags;};
struct alignas(8) Rights {uint64_t length;int level,type,fd;};
struct Wire {uint32_t magic,width,height,layers,format,pad;uint64_t usage,id;};
constexpr uint32_t kMagic=0x42484441;  // "ADHB"
SYSV int buffer_send(const AHardwareBuffer* b,int socket) {
    if(!b)return kBadValue;
    std::unique_ptr<AHardwareBuffer> copy;
    if(b->fd<0) {  // pixels of the engine's have no descriptor: a memory file with the same (one plane, wrap)
        AHardwareBuffer* made=nullptr;if(const int r=make({b->width,b->height,1,b->format,b->usage,0,0,0},&made,true))return r;
        copy.reset(made);copy->id=b->id;
        for(uint32_t y=0;y<b->height;++y)std::memcpy(copy->data+uint64_t{y}*copy->stride*copy->pixel,b->data+uint64_t{y}*b->stride*b->pixel,uint64_t{b->width}*b->pixel);
        b=copy.get();
    }
    Wire wire{kMagic,b->width,b->height,b->layers,b->format,0,b->usage,b->id};Rights rights{20,1,1,b->fd};  // CMSG_LEN(4), SOL_SOCKET, SCM_RIGHTS
    Iovec iov{&wire,sizeof wire};Msghdr message{nullptr,0,&iov,1,&rights,sizeof rights,0};
    int64_t r;do{r=adr_bionic::host_syscall(kSysSendmsg,socket,reinterpret_cast<int64_t>(&message),0);}while(r==-4);
    return r<0?static_cast<int>(r):0;
}
SYSV int buffer_receive(int socket,AHardwareBuffer** out) {
    if(!out)return kBadValue;
    Wire wire{};Rights rights{0,0,0,-1};Iovec iov{&wire,sizeof wire};Msghdr message{nullptr,0,&iov,1,&rights,sizeof rights,0};
    int64_t r;do{r=adr_bionic::host_syscall(kSysRecvmsg,socket,reinterpret_cast<int64_t>(&message),0x40000000);}while(r==-4);  // MSG_CMSG_CLOEXEC
    if(r<0)return static_cast<int>(r);
    const int fd=message.control_length>=20 && rights.level==1 && rights.type==1?rights.fd:-1;
    std::unique_ptr<AHardwareBuffer> b(new(std::nothrow) AHardwareBuffer);if(!b){close_fence(fd);return kNoMemory;}
    b->fd=fd;b->width=wire.width;b->height=wire.height;b->layers=wire.layers;b->format=wire.format;b->usage=wire.usage;b->id=wire.id;
    const Desc d{wire.width,wire.height,wire.layers,wire.format,wire.usage,0,0,0};
    // The sender is the app's own code, or not: the size must be the memory's before it is mapped.
    if(r!=sizeof wire || wire.magic!=kMagic || fd<0 || !valid(d) || !pixel_bytes(d.format) || !layout(*b) ||
       adr_bionic::memory_size(fd)<static_cast<int64_t>(b->bytes))return kInvalidOperation;
    if(!map(*b))return kNoMemory;
    *out=b.release();return 0;
}

// ------------------------------------------------ android.hardware.HardwareBuffer
AHardwareBuffer* of(jlong pointer){return reinterpret_cast<AHardwareBuffer*>(static_cast<uintptr_t>(pointer));}
struct JavaBuffer {jclass type;jfieldID pointer;jmethodID init;};
const JavaBuffer* java_buffer(JNIEnv* env) {
    static const JavaBuffer* const found=[env]()->const JavaBuffer* {
        jclass c=env->FindClass("android/hardware/HardwareBuffer");if(!c)return nullptr;
        auto* b=new JavaBuffer{static_cast<jclass>(env->NewGlobalRef(c)),env->GetFieldID(c,"mNativeObject","J"),env->GetMethodID(c,"<init>","(J)V")};
        env->DeleteLocalRef(c);return b->type && b->pointer && b->init?b:nullptr;
    }();
    return found;
}
SYSV AHardwareBuffer* buffer_from_java(JNIEnv* app,jobject object) {
    JNIEnv* env=AndroDosAppRealEnv(app);const JavaBuffer* java=java_buffer(env);
    return java && object && env->IsInstanceOf(object,java->type)?of(env->GetLongField(object,java->pointer)):nullptr;  // no reference taken, as the original
}
jobject java_object(JNIEnv* env,AHardwareBuffer* b) {
    const JavaBuffer* java=java_buffer(env);if(!java || !b)return nullptr;
    buffer_acquire(b);
    jobject object=env->NewObject(java->type,java->init,static_cast<jlong>(reinterpret_cast<uintptr_t>(b)));
    if(!object){buffer_release(b);env->ExceptionClear();}
    return object;
}
SYSV jobject buffer_to_java(JNIEnv* app,AHardwareBuffer* b){return java_object(AndroDosAppRealEnv(app),b);}
Desc description(jint width,jint height,jint format,jint layers,jlong usage) {
    return {static_cast<uint32_t>(width),static_cast<uint32_t>(height),static_cast<uint32_t>(layers),static_cast<uint32_t>(format),static_cast<uint64_t>(usage),0,0,0};
}
jlong java_create(JNIEnv*,jclass,jint width,jint height,jint format,jint layers,jlong usage) {
    AHardwareBuffer* b=nullptr;return make(description(width,height,format,layers,usage),&b)?0:static_cast<jlong>(reinterpret_cast<uintptr_t>(b));
}
jboolean java_supported(JNIEnv*,jclass,jint width,jint height,jint format,jint layers,jlong usage) {
    const Desc d=description(width,height,format,layers,usage);return buffer_supported(&d)?JNI_TRUE:JNI_FALSE;
}
void java_finalize(void* b){buffer_release(static_cast<AHardwareBuffer*>(b));}
jlong java_finalizer(JNIEnv*,jclass){return static_cast<jlong>(reinterpret_cast<uintptr_t>(&java_finalize));}
jint java_width(JNIEnv*,jclass,jlong p){return static_cast<jint>(of(p)->width);}
jint java_height(JNIEnv*,jclass,jlong p){return static_cast<jint>(of(p)->height);}
jint java_format(JNIEnv*,jclass,jlong p){return static_cast<jint>(of(p)->format);}
jint java_layers(JNIEnv*,jclass,jlong p){return static_cast<jint>(of(p)->layers);}
jlong java_usage(JNIEnv*,jclass,jlong p){return static_cast<jlong>(of(p)->usage);}
jlong java_size(jlong p){return static_cast<jlong>(of(p)->bytes);}
jlong java_id(jlong p){return static_cast<jlong>(of(p)->id);}
// A buffer in a Parcel is a reference to it (framework_parcel.h).
void java_write(JNIEnv* env,jclass,jlong p,jobject parcel) {
    auto* b=of(p);buffer_acquire(b);
    androdos_parcel::parceled<AHardwareBuffer>().write(env,parcel,std::shared_ptr<AHardwareBuffer>(b,[](AHardwareBuffer* a){buffer_release(a);}));
}
jlong java_read(JNIEnv* env,jclass,jobject parcel) {
    auto held=androdos_parcel::parceled<AHardwareBuffer>().read(env,parcel);
    buffer_acquire(held.get());return static_cast<jlong>(reinterpret_cast<uintptr_t>(held.get()));
}
JNINativeMethod methods[]={
    MAKE_JNI_NATIVE_METHOD("nWriteHardwareBufferToParcel","(JLandroid/os/Parcel;)V",java_write),
    MAKE_JNI_NATIVE_METHOD("nReadHardwareBufferFromParcel","(Landroid/os/Parcel;)J",java_read),
    MAKE_JNI_NATIVE_METHOD("nCreateHardwareBuffer","(IIIIJ)J",java_create),
    MAKE_JNI_NATIVE_METHOD("nIsSupported","(IIIIJ)Z",java_supported),
    MAKE_JNI_NATIVE_METHOD("nGetNativeFinalizer","()J",java_finalizer),
    MAKE_JNI_FAST_NATIVE_METHOD("nGetWidth","(J)I",java_width),
    MAKE_JNI_FAST_NATIVE_METHOD("nGetHeight","(J)I",java_height),
    MAKE_JNI_FAST_NATIVE_METHOD("nGetFormat","(J)I",java_format),
    MAKE_JNI_FAST_NATIVE_METHOD("nGetLayers","(J)I",java_layers),
    MAKE_JNI_FAST_NATIVE_METHOD("nGetUsage","(J)J",java_usage),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nEstimateSize","(J)J",java_size),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nGetId","(J)J",java_id),
};
const AdrNdkEntry kEntries[]={
    ADR_NDK_ENTRY("AHardwareBuffer_allocate",buffer_allocate),ADR_NDK_ENTRY("AHardwareBuffer_isSupported",buffer_supported),
    ADR_NDK_ENTRY("AHardwareBuffer_acquire",buffer_acquire),ADR_NDK_ENTRY("AHardwareBuffer_release",buffer_release),
    ADR_NDK_ENTRY("AHardwareBuffer_describe",buffer_describe),ADR_NDK_ENTRY("AHardwareBuffer_getId",buffer_id),
    ADR_NDK_ENTRY("AHardwareBuffer_lock",buffer_lock),ADR_NDK_ENTRY("AHardwareBuffer_lockAndGetInfo",buffer_lock_info),
    ADR_NDK_ENTRY("AHardwareBuffer_lockPlanes",buffer_lock_planes),ADR_NDK_ENTRY("AHardwareBuffer_unlock",buffer_unlock),
    ADR_NDK_ENTRY("AHardwareBuffer_sendHandleToUnixSocket",buffer_send),ADR_NDK_ENTRY("AHardwareBuffer_recvHandleFromUnixSocket",buffer_receive),
    ADR_NDK_ENTRY("AHardwareBuffer_fromHardwareBuffer",buffer_from_java),ADR_NDK_ENTRY("AHardwareBuffer_toHardwareBuffer",buffer_to_java),
};

// ---- framework_buffer.h.
AHardwareBuffer* bridge_make(uint32_t width,uint32_t height,uint32_t format,uint64_t usage) {
    AHardwareBuffer* b=nullptr;return make({width,height,1,format,usage,0,0,0},&b,true)?nullptr:b;
}
AHardwareBuffer* bridge_wrap(uint32_t width,uint32_t height,uint32_t format,uint64_t usage,uint32_t stride,void* pixels,void (*drop)(void*),void* context) {
    const uint32_t pixel=pixel_bytes(format);const uint64_t bytes=uint64_t{stride}*pixel*height;
    if(!valid({width,height,1,format,usage,0,0,0}) || !pixel || is_yuv(format) || stride<width || !pixels || !drop || bytes>(1ull<<31))return nullptr;
    auto* b=new(std::nothrow) AHardwareBuffer;if(!b)return nullptr;
    b->width=width;b->height=height;b->layers=1;b->format=format;b->usage=usage;b->stride=stride;b->rows=height;b->pixel=pixel;b->bytes=bytes;b->id=next_id();
    b->data=static_cast<unsigned char*>(pixels);b->drop=drop;b->context=context;return b;
}
void bridge_release(AHardwareBuffer* b){buffer_release(b);}
AHardwareBuffer* bridge_hold(const void* pointer) {
    auto& all=living();std::lock_guard<std::mutex> hold(all.lock);
    if(!pointer || !all.buffers.count(pointer))return nullptr;
    auto* b=static_cast<AHardwareBuffer*>(const_cast<void*>(pointer));
    int refs=b->refs.load();while(refs>0)if(b->refs.compare_exchange_weak(refs,refs+1))return b;
    return nullptr;  // its last reference is going now
}
void bridge_view(const AHardwareBuffer* b,AndroDosBufferView* out) {
    Planes planes;planes_of(b,&planes);
    *out={b->width,b->height,b->layers,b->format,b->usage,b->id,planes.count,{}};
    for(uint32_t i=0;i<planes.count;++i)out->plane[i]={static_cast<unsigned char*>(planes.planes[i].data),planes.planes[i].pixel_stride,planes.planes[i].row_stride};
}
AHardwareBuffer* bridge_from_java(JNIEnv* env,jobject object) {
    const JavaBuffer* java=java_buffer(env);if(!java || !object || !env->IsInstanceOf(object,java->type))return nullptr;
    auto* b=of(env->GetLongField(object,java->pointer));buffer_acquire(b);return b;
}
jobject bridge_to_java(JNIEnv* env,AHardwareBuffer* b){return java_object(env,b);}
const AndroDosBufferBridge kBridge{bridge_make,bridge_wrap,bridge_release,bridge_hold,bridge_view,bridge_from_java,bridge_to_java};
}

const AndroDosBufferBridge* AndroDosBufferBridgeGet(){return &kBridge;}
extern "C" __declspec(dllexport) const AndroDosBufferBridge* AndroDosArtVmBufferBridge(){return &kBridge;}
void* AndroDosNdkBufferSymbol(const char* name) noexcept {return AdrNdkFind(kEntries,name);}
bool AndroDosRegisterFrameworkHardwareBuffer(JNIEnv* env) {
    jclass type=env->FindClass("android/hardware/HardwareBuffer");if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,sizeof(methods)/sizeof(methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
