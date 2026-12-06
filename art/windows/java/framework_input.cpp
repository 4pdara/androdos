// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.view.InputChannel and InputEventReceiver natives (A2 input, part 1;
// art/framework/WINDOW-HOST.md). A channel pair is an in-process connection
// with one token (a real android.os.Binder, as the input dispatcher creates).
// Each Java InputChannel owns a handle to one end; dup shares the end, and the
// original NativeAllocationRegistry finalizer frees the handle. The host
// window session keeps the server end and gives the app the client end.
//
// Part 1 scope: channels, tokens, names and receivers attached to the app's
// MessageQueue. No events are dispatched yet: Win32 mouse, touch, key and IME
// translation (part 2) sends them through the server end.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <string>

namespace {
JavaVM* vm=nullptr;
struct Connection {
    std::string name;
    jobject token=nullptr;  // global ref, created with the pair
    std::atomic<bool> closed{false};
    ~Connection(){
        JNIEnv* env=nullptr;
        if(token && vm && vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK && env)env->DeleteGlobalRef(token);
    }
};
constexpr uint32_t kChannel=0x494e4348;   // 'INCH'
constexpr uint32_t kReceiver=0x494e5243;  // 'INRC'
struct Channel{uint32_t magic=kChannel;std::shared_ptr<Connection> connection;int side=0;bool disposed=false;};
struct Receiver{uint32_t magic=kReceiver;std::shared_ptr<Connection> connection;jobject receiver=nullptr;uint64_t finished=0;bool disposed=false;};
template<typename T> T* as(jlong value,uint32_t magic) {
    auto* object=reinterpret_cast<T*>(static_cast<uintptr_t>(value));
    return object && object->magic==magic ? object : nullptr;
}
jlong pointer(void* value){return static_cast<jlong>(reinterpret_cast<uintptr_t>(value));}
void throw_new(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
void release_channel(void* value){auto* channel=static_cast<Channel*>(value);if(channel){channel->magic=0;delete channel;}}

jlongArray channel_open_pair(JNIEnv* env,jclass,jstring name) {
    if(!name){throw_new(env,"java/lang/IllegalArgumentException","name must not be null");return nullptr;}
    auto connection=std::make_shared<Connection>();
    const char* text=env->GetStringUTFChars(name,nullptr);if(!text)return nullptr;
    connection->name=text;env->ReleaseStringUTFChars(name,text);
    auto binder=env->FindClass("android/os/Binder");if(!binder)return nullptr;
    auto constructor=env->GetMethodID(binder,"<init>","()V");if(!constructor)return nullptr;
    auto token=env->NewObject(binder,constructor);if(!token)return nullptr;
    connection->token=env->NewGlobalRef(token);env->DeleteLocalRef(token);env->DeleteLocalRef(binder);
    if(!connection->token){throw_new(env,"java/lang/OutOfMemoryError","input channel token");return nullptr;}
    auto* server=new(std::nothrow) Channel{kChannel,connection,0};
    auto* client=new(std::nothrow) Channel{kChannel,connection,1};
    if(!server || !client){delete server;delete client;throw_new(env,"java/lang/OutOfMemoryError","input channel");return nullptr;}
    auto result=env->NewLongArray(2);if(!result){delete server;delete client;return nullptr;}
    const jlong values[2]={pointer(server),pointer(client)};env->SetLongArrayRegion(result,0,2,values);
    return result;
}
jlong channel_finalizer(JNIEnv*,jclass){return pointer(reinterpret_cast<void*>(&release_channel));}
Channel* channel_or_throw(JNIEnv* env,jlong value) {
    auto* channel=as<Channel>(value,kChannel);
    if(!channel)throw_new(env,"java/lang/IllegalStateException","InputChannel is not initialized");
    return channel;
}
void channel_dispose(JNIEnv*,jobject,jlong value) {
    if(auto* channel=as<Channel>(value,kChannel)){channel->disposed=true;channel->connection->closed=true;}
}
// Channels never cross a process in AndroDos; they are passed by reference.
jlong channel_read_parcel(JNIEnv* env,jobject,jobject) {
    throw_new(env,"java/lang/UnsupportedOperationException","AndroDos input channels are not parceled");return 0;
}
void channel_write_parcel(JNIEnv* env,jobject,jobject,jlong) {
    throw_new(env,"java/lang/UnsupportedOperationException","AndroDos input channels are not parceled");
}
jlong channel_dup(JNIEnv* env,jobject,jlong value) {
    auto* channel=channel_or_throw(env,value);if(!channel)return 0;
    auto* copy=new(std::nothrow) Channel{kChannel,channel->connection,channel->side};
    if(!copy){throw_new(env,"java/lang/OutOfMemoryError","input channel");return 0;}
    return pointer(copy);
}
jobject channel_token(JNIEnv* env,jobject,jlong value) {
    auto* channel=as<Channel>(value,kChannel);
    return channel ? env->NewLocalRef(channel->connection->token) : nullptr;
}
jstring channel_name(JNIEnv* env,jobject,jlong value) {
    auto* channel=as<Channel>(value,kChannel);
    return channel ? env->NewStringUTF(channel->connection->name.c_str()) : nullptr;
}

jlong receiver_init(JNIEnv* env,jclass,jobject weak_receiver,jobject input_channel,jobject queue) {
    if(!input_channel || !queue){throw_new(env,"java/lang/IllegalArgumentException","InputEventReceiver needs a channel and a queue");return 0;}
    auto type=env->GetObjectClass(input_channel);if(!type)return 0;
    auto field=env->GetFieldID(type,"mPtr","J");env->DeleteLocalRef(type);if(!field)return 0;
    auto* channel=channel_or_throw(env,env->GetLongField(input_channel,field));if(!channel)return 0;
    if(channel->side!=1){throw_new(env,"java/lang/IllegalArgumentException","InputEventReceiver needs the client end of an input channel");return 0;}
    auto* receiver=new(std::nothrow) Receiver{kReceiver,channel->connection};
    if(!receiver){throw_new(env,"java/lang/OutOfMemoryError","InputEventReceiver");return 0;}
    receiver->receiver=env->NewWeakGlobalRef(weak_receiver);
    return pointer(receiver);
}
void receiver_dispose(JNIEnv* env,jclass,jlong value) {
    auto* receiver=as<Receiver>(value,kReceiver);if(!receiver)return;
    if(receiver->receiver)env->DeleteWeakGlobalRef(receiver->receiver);
    receiver->magic=0;delete receiver;
}
void receiver_finish(JNIEnv* env,jclass,jlong value,jint,jboolean) {
    auto* receiver=as<Receiver>(value,kReceiver);
    if(!receiver){throw_new(env,"java/lang/IllegalStateException","InputEventReceiver is disposed");return;}
    ++receiver->finished;
}
jboolean receiver_probably_has_input(JNIEnv*,jclass,jlong){return JNI_FALSE;}
void receiver_timeline(JNIEnv*,jclass,jlong,jint,jlong,jlong){}
jboolean receiver_consume_batched(JNIEnv*,jclass,jlong,jlong){return JNI_FALSE;}
jstring receiver_dump(JNIEnv* env,jclass,jlong value,jstring) {
    auto* receiver=as<Receiver>(value,kReceiver);
    std::string text=receiver?("AndroDos InputEventReceiver channel="+receiver->connection->name+" finished="+std::to_string(receiver->finished)):"disposed";
    return env->NewStringUTF(text.c_str());
}
JNINativeMethod channel_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeOpenInputChannelPair","(Ljava/lang/String;)[J",channel_open_pair),
    MAKE_JNI_NATIVE_METHOD("nativeGetFinalizer","()J",channel_finalizer),
    MAKE_JNI_NATIVE_METHOD("nativeDispose","(J)V",channel_dispose),
    MAKE_JNI_NATIVE_METHOD("nativeReadFromParcel","(Landroid/os/Parcel;)J",channel_read_parcel),
    MAKE_JNI_NATIVE_METHOD("nativeWriteToParcel","(Landroid/os/Parcel;J)V",channel_write_parcel),
    MAKE_JNI_NATIVE_METHOD("nativeDup","(J)J",channel_dup),
    MAKE_JNI_NATIVE_METHOD("nativeGetToken","(J)Landroid/os/IBinder;",channel_token),
    MAKE_JNI_NATIVE_METHOD("nativeGetName","(J)Ljava/lang/String;",channel_name)
};
JNINativeMethod receiver_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeInit","(Ljava/lang/ref/WeakReference;Landroid/view/InputChannel;Landroid/os/MessageQueue;)J",receiver_init),
    MAKE_JNI_NATIVE_METHOD("nativeDispose","(J)V",receiver_dispose),
    MAKE_JNI_NATIVE_METHOD("nativeFinishInputEvent","(JIZ)V",receiver_finish),
    MAKE_JNI_NATIVE_METHOD("nativeProbablyHasInput","(J)Z",receiver_probably_has_input),
    MAKE_JNI_NATIVE_METHOD("nativeReportTimeline","(JIJJ)V",receiver_timeline),
    MAKE_JNI_NATIVE_METHOD("nativeConsumeBatchedInputEvents","(JJ)Z",receiver_consume_batched),
    MAKE_JNI_NATIVE_METHOD("nativeDump","(JLjava/lang/String;)Ljava/lang/String;",receiver_dump)
};
template<size_t N> bool bind(JNIEnv* env,const char* name,JNINativeMethod (&methods)[N]) {
    auto type=env->FindClass(name);if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,N)==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
}

bool AndroDosRegisterFrameworkInput(JNIEnv* env) {
    if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return false;
    return bind(env,"android/view/InputChannel",channel_methods) && bind(env,"android/view/InputEventReceiver",receiver_methods);
}
