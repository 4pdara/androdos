// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.view.DisplayEventReceiver natives (Choreographer's vsync source).
// On a device the receiver reads vsync events from SurfaceFlinger through a
// Looper file descriptor. A1 runs the Activity lifecycle without presenting
// frames: receivers are real allocations freed by the original
// NativeAllocationRegistry, vsync requests are counted, and no vsync is
// delivered yet, so Choreographer never starts a frame. A2 adds the frame clock
// that presents windows on Windows. The display runs at 60 Hz (HostDisplayManager).
#include <windows.h>
#include <jni.h>
#include "framework_parcel.h"
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <new>

namespace {
constexpr uint32_t kReceiver=0x56535943;  // 'VSYC'
constexpr jlong kFrameIntervalNanos=16666667;
JavaVM* vm=nullptr;
struct Receiver{uint32_t magic;std::atomic<uint64_t> requested{0};jobject receiver=nullptr,data=nullptr;};
jclass vsync_class=nullptr;jmethodID vsync_schedule=nullptr;bool vsync_missing=false;
Receiver* as(jlong value) {
    auto* receiver=reinterpret_cast<Receiver*>(static_cast<uintptr_t>(value));
    return receiver && receiver->magic==kReceiver ? receiver : nullptr;
}
void release(void* value) {
    auto* receiver=static_cast<Receiver*>(value);if(!receiver)return;
    JNIEnv* env=nullptr;
    if(vm && vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK && env) {
        if(receiver->receiver)env->DeleteGlobalRef(receiver->receiver);
        if(receiver->data)env->DeleteGlobalRef(receiver->data);
    }
    receiver->magic=0;delete receiver;
}
jlong receiver_init(JNIEnv* env,jclass,jobject weak_receiver,jobject weak_data,jobject,jint,jint,jlong) {
    auto* receiver=new(std::nothrow) Receiver{kReceiver};
    if(!receiver){auto type=env->FindClass("java/lang/OutOfMemoryError");if(type)env->ThrowNew(type,"DisplayEventReceiver");return 0;}
    // Strong references to the WeakReference objects only; the receiver and its
    // event data themselves stay weakly reachable, as in the original JNI.
    receiver->receiver=weak_receiver?env->NewGlobalRef(weak_receiver):nullptr;
    receiver->data=weak_data?env->NewGlobalRef(weak_data):nullptr;
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(receiver));
}
jlong receiver_finalizer(JNIEnv*,jclass){return static_cast<jlong>(reinterpret_cast<uintptr_t>(&release));}
void receiver_schedule(JNIEnv* env,jclass,jlong value) {
    auto* receiver=as(value);if(!receiver)return;
    receiver->requested.fetch_add(1);
    if(vsync_missing || !receiver->receiver || !receiver->data)return;
    if(!vsync_class) {
        auto type=env->FindClass("com/androdos/host/HostVsync");
        if(!type){env->ExceptionClear();vsync_missing=true;return;}
        vsync_schedule=env->GetStaticMethodID(type,"schedule","(Ljava/lang/ref/WeakReference;Ljava/lang/ref/WeakReference;)V");
        if(!vsync_schedule){env->ExceptionClear();env->DeleteLocalRef(type);vsync_missing=true;return;}
        vsync_class=static_cast<jclass>(env->NewGlobalRef(type));env->DeleteLocalRef(type);
    }
    env->CallStaticVoidMethod(vsync_class,vsync_schedule,receiver->receiver,receiver->data);
}
jobject receiver_latest(JNIEnv* env,jclass,jlong value) {
    if(!as(value))return nullptr;
    auto type=env->FindClass("android/view/DisplayEventReceiver$VsyncEventData");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","()V");if(!constructor)return nullptr;
    auto data=env->NewObject(type,constructor);if(!data)return nullptr;
    auto interval=env->GetFieldID(type,"frameInterval","J");
    if(interval)env->SetLongField(data,interval,kFrameIntervalNanos);
    env->DeleteLocalRef(type);return data;
}
JNINativeMethod receiver_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeInit","(Ljava/lang/ref/WeakReference;Ljava/lang/ref/WeakReference;Landroid/os/MessageQueue;IIJ)J",receiver_init),
    MAKE_JNI_NATIVE_METHOD("nativeGetDisplayEventReceiverFinalizer","()J",receiver_finalizer),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeScheduleVsync","(J)V",receiver_schedule),
    MAKE_JNI_NATIVE_METHOD("nativeGetLatestVsyncEventData","(J)Landroid/view/DisplayEventReceiver$VsyncEventData;",receiver_latest)
};
// android.hardware.OverlayProperties: the hardware composer's overlay
// support (HardwareRenderer reads it for its display information). The
// display has the composer's default, as android_hardware_OverlayProperties'
// nCreateDefault makes it: RGBA_8888 buffers in BT.709/sRGB/full range, and
// mixed colour spaces. There are no LUTs.
constexpr uint32_t kOverlay=0x4f564c59;  // 'OVLY'
struct Combination{int32_t format,standard,transfer,range;};
struct Overlay{uint32_t magic=kOverlay;Combination combination;bool mixed_color_spaces;};
constexpr int32_t kRgba8888=1,kStandardBt709=1<<16,kTransferSrgb=2<<22,kRangeFull=1<<27,
    kStandardMask=63<<16,kTransferMask=31<<22,kRangeMask=7<<27;
void overlay_destroy(void* value){auto* overlay=static_cast<Overlay*>(value);if(overlay && overlay->magic==kOverlay){overlay->magic=0;delete overlay;}}
jlong overlay_destructor(JNIEnv*,jclass){return static_cast<jlong>(reinterpret_cast<uintptr_t>(&overlay_destroy));}
jlong overlay_create_default(JNIEnv* env,jclass) {
    auto* overlay=new(std::nothrow) Overlay{kOverlay,{kRgba8888,kStandardBt709,kTransferSrgb,kRangeFull},true};
    if(!overlay){auto oom=env->FindClass("java/lang/OutOfMemoryError");if(oom)env->ThrowNew(oom,"OverlayProperties");}
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(overlay));
}
Overlay* overlay_of(jlong value){auto* overlay=reinterpret_cast<Overlay*>(static_cast<uintptr_t>(value));return overlay && overlay->magic==kOverlay?overlay:nullptr;}
jboolean overlay_mixed(JNIEnv*,jclass,jlong value){auto* overlay=overlay_of(value);return overlay && overlay->mixed_color_spaces?JNI_TRUE:JNI_FALSE;}
jboolean overlay_supported(JNIEnv*,jclass,jlong value,jint dataspace,jint format) {
    auto* overlay=overlay_of(value);if(!overlay)return JNI_FALSE;
    const auto& c=overlay->combination;
    return c.format==format && c.standard==(dataspace&kStandardMask) && c.transfer==(dataspace&kTransferMask) && c.range==(dataspace&kRangeMask)?JNI_TRUE:JNI_FALSE;
}
jobjectArray overlay_luts(JNIEnv*,jclass,jlong){return nullptr;}  // no LUT support
void overlay_write(JNIEnv* env,jclass,jlong value,jobject parcel) {
    auto* overlay=overlay_of(value);androdos_parcel::Data data(env,parcel);if(!data)return;
    data.write(int32_t{overlay!=nullptr});if(overlay){data.write(overlay->combination);data.write(int32_t{overlay->mixed_color_spaces});}
}
jlong overlay_read(JNIEnv* env,jclass,jobject parcel) {
    androdos_parcel::Data data(env,parcel);int32_t there=0,mixed=0;Combination combination{};
    if(!data || !data.read(there) || !there || !data.read(combination) || !data.read(mixed))return 0;
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(new(std::nothrow) Overlay{kOverlay,combination,mixed!=0}));
}
JNINativeMethod overlay_methods[]={
    MAKE_JNI_NATIVE_METHOD("nWriteOverlayPropertiesToParcel","(JLandroid/os/Parcel;)V",overlay_write),
    MAKE_JNI_NATIVE_METHOD("nReadOverlayPropertiesFromParcel","(Landroid/os/Parcel;)J",overlay_read),
    MAKE_JNI_NATIVE_METHOD("nGetDestructor","()J",overlay_destructor),
    MAKE_JNI_NATIVE_METHOD("nCreateDefault","()J",overlay_create_default),
    MAKE_JNI_NATIVE_METHOD("nSupportMixedColorSpaces","(J)Z",overlay_mixed),
    MAKE_JNI_NATIVE_METHOD("nIsCombinationSupported","(JII)Z",overlay_supported),
    MAKE_JNI_NATIVE_METHOD("nGetLutProperties","(J)[Landroid/hardware/LutProperties;",overlay_luts)
};
}

bool AndroDosRegisterFrameworkDisplay(JNIEnv* env) {
    if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return false;
    auto type=env->FindClass("android/view/DisplayEventReceiver");if(!type)return false;
    const bool okay=env->RegisterNatives(type,receiver_methods,sizeof(receiver_methods)/sizeof(receiver_methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);if(!okay || env->ExceptionCheck())return false;
    auto overlay=env->FindClass("android/hardware/OverlayProperties");if(!overlay)return false;
    const bool registered=env->RegisterNatives(overlay,overlay_methods,sizeof(overlay_methods)/sizeof(overlay_methods[0]))==JNI_OK;
    env->DeleteLocalRef(overlay);return registered && !env->ExceptionCheck();
}
