// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.view.SurfaceControl natives: the AndroDos compositor model, the part
// of SurfaceFlinger an app process talks to. Layers and transactions are real
// objects owned by the original NativeAllocationRegistry finalizers.
//
// A1 scope: create, merge, clear and apply transactions, create and disconnect
// layers, unique transaction IDs and frame-timeline vsync IDs. A transaction
// carries no layer properties yet; the property setters stay unregistered, so
// an app that reaches one gets UnsatisfiedLinkError naming exactly what A2
// implements next (A2 presents layers in a Windows window).
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <new>
#include <memory>
#include <string>

namespace {
constexpr uint32_t kLayer=0x4c415952;        // 'LAYR'
constexpr uint32_t kTransaction=0x54584e53;  // 'TXNS'
std::atomic<uint64_t> next_transaction_id{1};
std::atomic<uint64_t> applied_transactions{0};
std::atomic<jint> next_layer_id{1};
// One layer (SurfaceFlinger's Layer); every Java SurfaceControl holds a handle,
// and copies share the layer, which lives until its last handle is released.
struct LayerState{jint id=0;std::string name;jint width=0,height=0,format=0,flags=0;
    std::shared_ptr<LayerState> parent;std::atomic<bool> connected{true};std::atomic<jint> transform_hint{0};};
struct Layer{uint32_t magic=kLayer;std::shared_ptr<LayerState> state;};
struct Transaction{uint32_t magic=kTransaction;uint64_t id=0;uint64_t merged=0;jlong frame_vsync_id=-1;};
template<typename T> T* as(jlong value,uint32_t magic) {
    auto* object=reinterpret_cast<T*>(static_cast<uintptr_t>(value));
    return object && object->magic==magic ? object : nullptr;
}
void throw_new(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
void release_layer(void* value){auto* layer=static_cast<Layer*>(value);if(layer){layer->magic=0;delete layer;}}
void release_transaction(void* value){auto* transaction=static_cast<Transaction*>(value);if(transaction){transaction->magic=0;delete transaction;}}
// No jank listeners or trusted-presentation callbacks exist yet; their
// finalizers only ever see null.
void release_nothing(void*){}
jlong function(void (*free_function)(void*)){return static_cast<jlong>(reinterpret_cast<uintptr_t>(free_function));}

jlong layer_create(JNIEnv* env,jclass,jobject,jstring name,jint width,jint height,jint format,jint flags,jlong parent,jobject) {
    auto* parent_layer=parent?as<Layer>(parent,kLayer):nullptr;
    if(parent && !parent_layer){throw_new(env,"java/lang/IllegalArgumentException","Unknown parent SurfaceControl");return 0;}
    auto* layer=new(std::nothrow) Layer;
    if(layer)layer->state=std::make_shared<LayerState>();
    if(!layer || !layer->state){delete layer;throw_new(env,"android/view/Surface$OutOfResourcesException","Couldn't allocate SurfaceControl native object");return 0;}
    auto& state=*layer->state;state.id=next_layer_id.fetch_add(1);
    if(name){const char* text=env->GetStringUTFChars(name,nullptr);if(text){state.name=text;env->ReleaseStringUTFChars(name,text);}}
    state.width=width;state.height=height;state.format=format;state.flags=flags;
    if(parent_layer)state.parent=parent_layer->state;
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(layer));
}
jlong layer_copy(JNIEnv* env,jclass,jlong value) {
    auto* layer=as<Layer>(value,kLayer);
    if(!layer){throw_new(env,"java/lang/IllegalArgumentException","Unknown SurfaceControl");return 0;}
    auto* copy=new(std::nothrow) Layer{kLayer,layer->state};
    if(!copy){throw_new(env,"java/lang/OutOfMemoryError","SurfaceControl");return 0;}
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(copy));
}
// The layer handle (the IBinder SurfaceFlinger gives a layer) identifies the
// shared layer, so copies of one SurfaceControl have the same handle.
jlong layer_handle(JNIEnv*,jclass,jlong value){auto* layer=as<Layer>(value,kLayer);return layer?static_cast<jlong>(reinterpret_cast<uintptr_t>(layer->state.get())):0;}
jint layer_id(JNIEnv*,jclass,jlong value){auto* layer=as<Layer>(value,kLayer);return layer?layer->state->id:-1;}
jlong layer_finalizer(JNIEnv*,jclass){return function(&release_layer);}
void layer_disconnect(JNIEnv*,jclass,jlong value){if(auto* layer=as<Layer>(value,kLayer))layer->state->connected=false;}
jlong transaction_create(JNIEnv* env,jclass) {
    auto* transaction=new(std::nothrow) Transaction;
    if(!transaction){throw_new(env,"java/lang/OutOfMemoryError","SurfaceControl.Transaction");return 0;}
    transaction->id=next_transaction_id.fetch_add(1);
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(transaction));
}
jlong transaction_finalizer(JNIEnv*,jclass){return function(&release_transaction);}
Transaction* transaction_or_throw(JNIEnv* env,jlong value) {
    auto* transaction=as<Transaction>(value,kTransaction);
    if(!transaction)throw_new(env,"java/lang/IllegalArgumentException","Unknown SurfaceControl.Transaction");
    return transaction;
}
void transaction_apply(JNIEnv* env,jclass,jlong value,jboolean,jboolean) {
    auto* transaction=transaction_or_throw(env,value);if(!transaction)return;
    applied_transactions.fetch_add(1);transaction->merged=0;transaction->frame_vsync_id=-1;
}
void transaction_merge(JNIEnv* env,jclass,jlong into,jlong from) {
    auto* target=transaction_or_throw(env,into);if(!target)return;
    auto* source=transaction_or_throw(env,from);if(!source)return;
    target->merged+=source->merged+1;source->merged=0;source->frame_vsync_id=-1;
}
void transaction_clear(JNIEnv* env,jclass,jlong value) {
    auto* transaction=transaction_or_throw(env,value);if(!transaction)return;
    transaction->merged=0;transaction->frame_vsync_id=-1;
}
jlong transaction_id(JNIEnv* env,jclass,jlong value) {
    auto* transaction=transaction_or_throw(env,value);return transaction?static_cast<jlong>(transaction->id):0;
}
void transaction_frame_vsync(JNIEnv* env,jclass,jlong value,jlong vsync_id) {
    auto* transaction=transaction_or_throw(env,value);if(transaction)transaction->frame_vsync_id=vsync_id;
}
// The buffer transform hint for the layer's producer (rotation). A null layer
// (a window without a surface yet) is ignored, as in the original JNI.
void layer_set_transform_hint(JNIEnv*,jclass,jlong value,jint hint){if(auto* layer=as<Layer>(value,kLayer))layer->state->transform_hint=hint;}
jint layer_get_transform_hint(JNIEnv*,jclass,jlong value){auto* layer=as<Layer>(value,kLayer);return layer?layer->state->transform_hint.load():0;}
jlong jank_finalizer(JNIEnv*,jclass){return function(&release_nothing);}
jlong presentation_finalizer(JNIEnv*,jclass){return function(&release_nothing);}
JNINativeMethod surface_control_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeCreate","(Landroid/view/SurfaceSession;Ljava/lang/String;IIIIJLandroid/os/Parcel;)J",layer_create),
    MAKE_JNI_NATIVE_METHOD("nativeGetNativeSurfaceControlFinalizer","()J",layer_finalizer),
    MAKE_JNI_NATIVE_METHOD("nativeDisconnect","(J)V",layer_disconnect),
    MAKE_JNI_NATIVE_METHOD("nativeCreateTransaction","()J",transaction_create),
    MAKE_JNI_NATIVE_METHOD("nativeGetNativeTransactionFinalizer","()J",transaction_finalizer),
    MAKE_JNI_NATIVE_METHOD("nativeApplyTransaction","(JZZ)V",transaction_apply),
    MAKE_JNI_NATIVE_METHOD("nativeMergeTransaction","(JJ)V",transaction_merge),
    MAKE_JNI_NATIVE_METHOD("nativeClearTransaction","(J)V",transaction_clear),
    MAKE_JNI_NATIVE_METHOD("nativeGetTransactionId","(J)J",transaction_id),
    MAKE_JNI_NATIVE_METHOD("nativeSetFrameTimelineVsync","(JJ)V",transaction_frame_vsync),
    MAKE_JNI_NATIVE_METHOD("nativeGetJankDataListenerWrapperFinalizer","()J",jank_finalizer),
    MAKE_JNI_NATIVE_METHOD("getNativeTrustedPresentationCallbackFinalizer","()J",presentation_finalizer),
    MAKE_JNI_NATIVE_METHOD("nativeSetTransformHint","(JI)V",layer_set_transform_hint),
    MAKE_JNI_NATIVE_METHOD("nativeGetTransformHint","(J)I",layer_get_transform_hint),
    MAKE_JNI_NATIVE_METHOD("nativeCopyFromSurfaceControl","(J)J",layer_copy),
    MAKE_JNI_NATIVE_METHOD("nativeGetHandle","(J)J",layer_handle),
    MAKE_JNI_NATIVE_METHOD("nativeGetLayerId","(J)I",layer_id)
};
}

bool AndroDosRegisterFrameworkSurface(JNIEnv* env) {
    auto type=env->FindClass("android/view/SurfaceControl");if(!type)return false;
    const bool okay=env->RegisterNatives(type,surface_control_methods,sizeof(surface_control_methods)/sizeof(surface_control_methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
