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
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdint>
#include <cstdlib>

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
}

bool AndroDosRegisterFrameworkDisplay(JNIEnv* env) {
    if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return false;
    auto type=env->FindClass("android/view/DisplayEventReceiver");if(!type)return false;
    const bool okay=env->RegisterNatives(type,receiver_methods,sizeof(receiver_methods)/sizeof(receiver_methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
