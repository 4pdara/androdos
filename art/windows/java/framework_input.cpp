// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.view.InputChannel and InputEventReceiver natives (A2 input;
// art/framework/WINDOW-HOST.md). A channel pair is an in-process connection
// with one token (a real android.os.Binder, as the input dispatcher creates).
// Each Java InputChannel owns a handle to one end; dup shares the end, and the
// original NativeAllocationRegistry finalizer frees the handle. The host
// window session keeps the server end and gives the app the client end.
//
// Events: the server end (the window thread translating Win32 input, or the
// host) queues MotionEvents on the connection and signals the client's
// Windows event. An InputEventReceiver registers that event as a source of its
// MessageQueue (framework_queue.cpp), so the receiver's Looper thread wakes in
// pollOnce and the original InputEventReceiver.dispatchInputEvent runs, as
// NativeInputEventReceiver does from its Looper fd callback. finishInputEvent
// reports each sequence number and whether it was handled back to the server.
// Events are delivered as they arrive; moves the app has not taken yet are
// batched into one with history (queue_motion).
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>
#include "framework_motion.h"

uint64_t AndroDosQueueAddSource(jlong,HANDLE,void (*)(JNIEnv*,void*),void*);
void AndroDosQueueRemoveSource(jlong,uint64_t);
int64_t AndroDosUptimeNanos();

namespace {
using androdos::input::MotionEvent;
JavaVM* vm=nullptr;
jmethodID dispatch_input_event=nullptr,reference_get=nullptr,on_focus_event=nullptr,key_obtain=nullptr;jclass key_class=nullptr;jfieldID queue_ptr=nullptr;
// A motion event, a key event, or a window focus change (the dispatcher's FocusEvent).
// typed: the character the key types with the Windows keyboard layout ('\n' Enter, '\b' Backspace), or 0.
struct KeyMessage{int32_t action=0,key_code=0,scan_code=0,meta=0,repeat=0,flags=0;int64_t down_time=0,event_time=0;char16_t typed=0;};
struct Message{uint32_t seq=0;std::unique_ptr<MotionEvent> motion;bool focus_event=false,has_focus=false;bool key_event=false;KeyMessage key;};
struct Connection {
    std::string name;
    jobject token=nullptr;  // global ref, created with the pair
    // Open handles per end (0 server, 1 client), as dup'ed socket fds: an end
    // closes when its last handle does. A receiver holds a client handle.
    std::atomic<int> open[2]{0,0};
    bool connected() const {return open[0].load()>0 && open[1].load()>0;}
    HANDLE client_event=CreateEventW(nullptr,FALSE,FALSE,nullptr);  // events queued for the client
    std::mutex lock;std::deque<Message> to_client;uint32_t next_seq=1;
    uint64_t sent=0,finished=0,handled=0;
    ~Connection(){
        JNIEnv* env=nullptr;
        if(token && vm && vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK && env)env->DeleteGlobalRef(token);
        if(client_event)CloseHandle(client_event);
    }
};
constexpr uint32_t kChannel=0x494e4348;   // 'INCH'
constexpr uint32_t kReceiver=0x494e5243;  // 'INRC'
struct Channel{uint32_t magic=kChannel;std::shared_ptr<Connection> connection;int side=0;bool disposed=false;};
struct Receiver{uint32_t magic=kReceiver;std::shared_ptr<Connection> connection;jobject receiver=nullptr;  // global ref to the WeakReference
   uint64_t finished=0;bool disposed=false;
    jlong queue=0;uint64_t source=0;
    // Presses that type a character and that the app has not finished yet, by
    // sequence number, and the Enter that pressed a number pad's "=" (its
    // release is not the app's either). The receiver's thread only.
    std::map<uint32_t,KeyMessage> typed{};int64_t taken_enter=-1;
    std::shared_ptr<std::atomic<bool>> alive=std::make_shared<std::atomic<bool>>(true);};
template<typename T> T* as(jlong value,uint32_t magic) {
    auto* object=reinterpret_cast<T*>(static_cast<uintptr_t>(value));
    return object && object->magic==magic ? object : nullptr;
}
jlong pointer(void* value){return static_cast<jlong>(reinterpret_cast<uintptr_t>(value));}
void throw_new(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
Channel* new_channel(const std::shared_ptr<Connection>& connection,int side) {
    auto* channel=new(std::nothrow) Channel{kChannel,connection,side};
    if(channel)connection->open[side].fetch_add(1);
    return channel;
}
void close_handle(Channel& channel){if(!channel.disposed){channel.disposed=true;channel.connection->open[channel.side].fetch_sub(1);}}
void release_channel(void* value){auto* channel=static_cast<Channel*>(value);if(channel){close_handle(*channel);channel->magic=0;delete channel;}}

jlongArray channel_open_pair(JNIEnv* env,jclass,jstring name) {
    if(!name){throw_new(env,"java/lang/IllegalArgumentException","name must not be null");return nullptr;}
    auto connection=std::make_shared<Connection>();
    if(!connection->client_event){throw_new(env,"java/lang/IllegalStateException","input channel event");return nullptr;}
    const char* text=env->GetStringUTFChars(name,nullptr);if(!text)return nullptr;
    connection->name=text;env->ReleaseStringUTFChars(name,text);
    auto binder=env->FindClass("android/os/Binder");if(!binder)return nullptr;
    auto constructor=env->GetMethodID(binder,"<init>","()V");if(!constructor)return nullptr;
    auto token=env->NewObject(binder,constructor);if(!token)return nullptr;
    connection->token=env->NewGlobalRef(token);env->DeleteLocalRef(token);env->DeleteLocalRef(binder);
    if(!connection->token){throw_new(env,"java/lang/OutOfMemoryError","input channel token");return nullptr;}
    auto* server=new_channel(connection,0);
    auto* client=new_channel(connection,1);
    if(!server || !client){release_channel(server);release_channel(client);throw_new(env,"java/lang/OutOfMemoryError","input channel");return nullptr;}
    auto result=env->NewLongArray(2);if(!result){release_channel(server);release_channel(client);return nullptr;}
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
    if(auto* channel=as<Channel>(value,kChannel))close_handle(*channel);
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
    auto* copy=new_channel(channel->connection,channel->side);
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
Channel* channel_of(JNIEnv* env,jobject input_channel) {
    if(!input_channel)return nullptr;
    auto type=env->GetObjectClass(input_channel);if(!type)return nullptr;
    auto field=env->GetFieldID(type,"mPtr","J");env->DeleteLocalRef(type);if(!field)return nullptr;
    return as<Channel>(env->GetLongField(input_channel,field),kChannel);
}

// HostKeypad (WINDOW-HOST.md, "Keys on a number pad"): the button of the app's own
// number pad for a key, as x<<32|y in the window, or -1; touched as by the user.
jclass keypad_class=nullptr;jmethodID keypad_press=nullptr,keypad_enter=nullptr;
bool touch_keypad(JNIEnv* env,const std::shared_ptr<Connection>& connection,const KeyMessage& key) {
    if(!keypad_class || env->ExceptionCheck())return false;
    const jlong at=key.typed=='\n'?env->CallStaticLongMethod(keypad_class,keypad_enter)
        :env->CallStaticLongMethod(keypad_class,keypad_press,static_cast<jint>(key.typed),static_cast<jint>(key.key_code));
    if(env->ExceptionCheck()){env->ExceptionClear();return false;}
    if(at<0)return false;
    using namespace androdos::input;
    const int64_t now=AndroDosUptimeNanos();const float x=static_cast<float>(at>>32),y=static_cast<float>(at&0xffffffff);
    Message down,up;
    down.motion=make_pointer_event(1,kSourceTouchscreen,kActionDown,0,0,kToolTypeFinger,now,now,x,y,1.f);
    up.motion=make_pointer_event(1,kSourceTouchscreen,kActionUp,0,0,kToolTypeFinger,now,now,x,y,0.f);
    if(!down.motion || !up.motion)return false;
    {std::lock_guard<std::mutex> hold(connection->lock);
     // Before the keys that already wait: typed quickly, "5" and Enter are still "5" and "=".
     down.seq=connection->next_seq++;up.seq=connection->next_seq++;connection->sent+=2;
     connection->to_client.push_front(std::move(up));connection->to_client.push_front(std::move(down));}
    SetEvent(connection->client_event);
    // Never which key: it can be a digit of a PIN.
    std::fputs("ANDRODOS_KEYPAD=touched\n",stderr);std::fflush(stderr);
    return true;
}

// The receiver's MessageQueue source: dispatch every queued event to the
// original InputEventReceiver on its Looper thread.
void receiver_ready(JNIEnv* env,void* context) {
    auto* receiver=static_cast<Receiver*>(context);
    // Dispatch can dispose this receiver (the window goes away): keep what the
    // loop needs and stop once it is gone.
    const auto alive=receiver->alive;const auto connection=receiver->connection;const jobject weak=receiver->receiver;
    while(alive->load()) {
        Message message;
        {std::lock_guard<std::mutex> hold(connection->lock);
         if(connection->to_client.empty())break;
         message=std::move(connection->to_client.front());connection->to_client.pop_front();}
        auto target=env->CallObjectMethod(weak,reference_get);
        if(env->ExceptionCheck())return;
        if(message.focus_event) {
            // As NativeInputEventReceiver: onFocusEvent, then finished (not counted).
            if(target){env->CallVoidMethod(target,on_focus_event,message.has_focus?JNI_TRUE:JNI_FALSE);env->DeleteLocalRef(target);}
            if(env->ExceptionCheck())return;
            continue;
        }
        if(message.key_event && message.key.typed) {
            const auto& key=message.key;
            // Enter on a number pad: decided before the app gets it (HostKeypad.enter).
            const bool enter=key.typed=='\n';
            if(enter && key.action==0 && key.repeat==0)receiver->taken_enter=target && touch_keypad(env,connection,key)?key.down_time:-1;
            if(enter && receiver->taken_enter==key.down_time) {
                if(target)env->DeleteLocalRef(target);
                std::lock_guard<std::mutex> hold(connection->lock);++connection->finished;++connection->handled;continue;
            }
            if(!enter && target && key.action==0 && key.repeat==0)receiver->typed[message.seq]=key;
        }
        // KeyEvents from the virtual keyboard device (-1), source KEYBOARD.
        const bool move=message.motion && (message.motion->action==androdos::input::kActionMove || message.motion->action==androdos::input::kActionHoverMove);
        auto event=!target?nullptr:message.key_event
            ?env->CallStaticObjectMethod(key_class,key_obtain,androdos::input::next_event_id(),static_cast<jlong>(message.key.down_time),
                static_cast<jlong>(message.key.event_time),message.key.action,message.key.key_code,message.key.repeat,message.key.meta,
                -1,message.key.scan_code,message.key.flags,0x101,0,static_cast<jbyteArray>(nullptr),static_cast<jstring>(nullptr))
            :androdos::input::obtain_java_event(env,std::move(message.motion));
        if(!move || !target || !event)std::fprintf(stderr,"ANDRODOS_INPUT=dispatch channel=%s seq=%u receiver=%d event=%d\n",connection->name.c_str(),message.seq,target?1:0,event?1:0);if(!move)std::fflush(stderr);
        if(target && event && !env->ExceptionCheck())env->CallVoidMethod(target,dispatch_input_event,static_cast<jint>(message.seq),event);
        else {std::lock_guard<std::mutex> hold(connection->lock);++connection->finished;}  // dropped: no receiver
        if(event)env->DeleteLocalRef(event);
        if(target)env->DeleteLocalRef(target);
        if(env->ExceptionCheck())return;  // the Looper rethrows it from pollOnce
    }
}
jlong receiver_init(JNIEnv* env,jclass,jobject weak_receiver,jobject input_channel,jobject queue) {
    if(!input_channel || !queue){throw_new(env,"java/lang/IllegalArgumentException","InputEventReceiver needs a channel and a queue");return 0;}
    auto type=env->GetObjectClass(input_channel);if(!type)return 0;
    auto field=env->GetFieldID(type,"mPtr","J");env->DeleteLocalRef(type);if(!field)return 0;
    auto* channel=channel_or_throw(env,env->GetLongField(input_channel,field));if(!channel)return 0;
    if(channel->side!=1){throw_new(env,"java/lang/IllegalArgumentException","InputEventReceiver needs the client end of an input channel");return 0;}
    if(channel->disposed){throw_new(env,"java/lang/IllegalStateException","InputChannel is disposed");return 0;}
    auto* receiver=new(std::nothrow) Receiver{kReceiver,channel->connection};
    if(!receiver){throw_new(env,"java/lang/OutOfMemoryError","InputEventReceiver");return 0;}
    channel->connection->open[1].fetch_add(1);
    receiver->receiver=weak_receiver?env->NewGlobalRef(weak_receiver):nullptr;
    if(!receiver->receiver){delete receiver;throw_new(env,"java/lang/IllegalArgumentException","InputEventReceiver needs its WeakReference");return 0;}
    receiver->queue=env->GetLongField(queue,queue_ptr);
    receiver->source=AndroDosQueueAddSource(receiver->queue,channel->connection->client_event,&receiver_ready,receiver);
    if(!receiver->source) {
        env->DeleteGlobalRef(receiver->receiver);channel->connection->open[1].fetch_sub(1);
        delete receiver;throw_new(env,"java/lang/IllegalStateException","Cannot attach the input channel to the MessageQueue");return 0;
    }
    std::fprintf(stderr,"ANDRODOS_INPUT=receiver channel=%s queue=%lld source=%llu\n",channel->connection->name.c_str(),static_cast<long long>(receiver->queue),static_cast<unsigned long long>(receiver->source));std::fflush(stderr);
    // Events queued before the receiver existed are delivered now.
    {std::lock_guard<std::mutex> hold(channel->connection->lock);if(!channel->connection->to_client.empty())SetEvent(channel->connection->client_event);}
    return pointer(receiver);
}
void receiver_dispose(JNIEnv* env,jclass,jlong value) {
    auto* receiver=as<Receiver>(value,kReceiver);if(!receiver)return;
    AndroDosQueueRemoveSource(receiver->queue,receiver->source);
    if(receiver->receiver)env->DeleteGlobalRef(receiver->receiver);
    receiver->connection->open[1].fetch_sub(1);
    receiver->alive->store(false);receiver->disposed=true;receiver->magic=0;delete receiver;
}
void receiver_finish(JNIEnv* env,jclass,jlong value,jint seq,jboolean handled) {
    auto* receiver=as<Receiver>(value,kReceiver);
    if(!receiver){throw_new(env,"java/lang/IllegalStateException","InputEventReceiver is disposed");return;}
    ++receiver->finished;
    const auto connection=receiver->connection;KeyMessage key;
    if(const auto pressed=receiver->typed.find(static_cast<uint32_t>(seq));pressed!=receiver->typed.end()) {
        key=pressed->second;receiver->typed.erase(pressed);
    }
    {std::lock_guard<std::mutex> hold(connection->lock);
     ++connection->finished;if(handled)++connection->handled;}
    if(!handled && key.typed)touch_keypad(env,connection,key);
}
jboolean receiver_probably_has_input(JNIEnv*,jclass,jlong value) {
    auto* receiver=as<Receiver>(value,kReceiver);if(!receiver)return JNI_FALSE;
    std::lock_guard<std::mutex> hold(receiver->connection->lock);
    return receiver->connection->to_client.empty()?JNI_FALSE:JNI_TRUE;
}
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

namespace {
// Queues a motion event; the connection's lock is held. A move that the app
// has not taken yet gets the new one's sample, with the earlier ones as its
// history, as InputConsumer batches moves: an app that takes longer over a
// move than the mouse takes to send the next one (a map) is at most one event
// behind, not a queue of them.
bool queue_motion(Connection& connection,std::unique_ptr<MotionEvent> event) {
    using namespace androdos::input;
    if((event->action==kActionMove || event->action==kActionHoverMove) && !connection.to_client.empty()) {
        auto* last=connection.to_client.back().motion.get();
        if(last && last->action==event->action && last->source==event->source && last->device_id==event->device_id && last->down_time==event->down_time &&
           last->button_state==event->button_state && last->meta_state==event->meta_state && last->pointer_count()==event->pointer_count() && last->history_size()<256) {
            last->sample_times.push_back(event->sample_times.back());
            last->samples.insert(last->samples.end(),event->samples.end()-static_cast<ptrdiff_t>(event->pointer_count()),event->samples.end());
            return true;
        }
    }
    Message message;message.seq=connection.next_seq++;message.motion=std::move(event);
    connection.to_client.push_back(std::move(message));++connection.sent;
    return SetEvent(connection.client_event)!=FALSE;
}
}

// The server end as an input target for the engine's window thread.
struct AndroDosInputTarget{std::shared_ptr<Connection> connection;};
AndroDosInputTarget* AndroDosInputTargetFromChannel(JNIEnv* env,jobject server_channel) {
    auto* channel=channel_of(env,server_channel);
    if(!channel || channel->side!=0)return nullptr;
    return new(std::nothrow) AndroDosInputTarget{channel->connection};
}
void AndroDosInputTargetRelease(AndroDosInputTarget* target){delete target;}
// Queues a one-pointer event (window coordinates) and wakes the receiver.
bool AndroDosInputSendPointer(AndroDosInputTarget* target,uint32_t source,int32_t action,int32_t action_button,int32_t button_state,
        int32_t tool_type,int64_t down_time,int64_t event_time,float x,float y) {
    if(!target || !target->connection->connected())return false;  // DEAD_OBJECT
    auto event=androdos::input::make_pointer_event(1,source,action,action_button,button_state,tool_type,down_time,event_time,x,y,
        action==androdos::input::kActionUp || action==androdos::input::kActionHoverMove?0.f:1.f);
    if(!event)return false;
    std::lock_guard<std::mutex> hold(target->connection->lock);
    return queue_motion(*target->connection,std::move(event));
}
// Queues a mouse event (MOUSE source, mouse tool): hover enter/move/exit and
// wheel scrolls (AXIS_VSCROLL/AXIS_HSCROLL in detents, positive up/right).
bool AndroDosInputSendMouse(AndroDosInputTarget* target,int32_t action,int32_t button_state,int64_t down_time,int64_t event_time,
        float x,float y,float vscroll,float hscroll) {
    if(!target || !target->connection->connected())return false;
    auto event=androdos::input::make_pointer_event(1,androdos::input::kSourceMouse,action,0,button_state,androdos::input::kToolTypeMouse,
        down_time,event_time,x,y,0.f);
    if(!event)return false;
    event->samples[0].set(9,vscroll);event->samples[0].set(10,hscroll);  // AXIS_VSCROLL, AXIS_HSCROLL
    std::lock_guard<std::mutex> hold(target->connection->lock);
    return queue_motion(*target->connection,std::move(event));
}
// Queues a key event (KEYBOARD source, virtual keyboard device). typed: KeyMessage.
bool AndroDosInputSendKey(AndroDosInputTarget* target,int32_t action,int32_t key_code,int32_t scan_code,int32_t meta,int32_t repeat,
        int32_t flags,int64_t down_time,int64_t event_time,char16_t typed) {
    if(!target || !target->connection->connected())return false;
    std::lock_guard<std::mutex> hold(target->connection->lock);
    Message message;message.seq=target->connection->next_seq++;message.key_event=true;
    message.key=KeyMessage{action,key_code,scan_code,meta,repeat,flags,down_time,event_time,typed};
    target->connection->to_client.push_back(std::move(message));++target->connection->sent;
    return SetEvent(target->connection->client_event)!=FALSE;
}
// Queues a window focus change, as the input dispatcher sends a FocusEvent.
bool AndroDosInputSendFocus(AndroDosInputTarget* target,bool has_focus) {
    if(!target || !target->connection->connected())return false;
    std::lock_guard<std::mutex> hold(target->connection->lock);
    Message message;message.seq=target->connection->next_seq++;message.focus_event=true;message.has_focus=has_focus;
    target->connection->to_client.push_back(std::move(message));
    return SetEvent(target->connection->client_event)!=FALSE;
}
// {sent, finished, handled} for the connection.
void AndroDosInputCounts(AndroDosInputTarget* target,uint64_t counts[3]) {
    counts[0]=counts[1]=counts[2]=0;if(!target)return;
    std::lock_guard<std::mutex> hold(target->connection->lock);
    counts[0]=target->connection->sent;counts[1]=target->connection->finished;counts[2]=target->connection->handled;
}

// HostKeypad, once the host's classes are there (AndroDosRegisterHostCompositor).
bool AndroDosInputSetKeypad(JNIEnv* env) {
    auto keypad=env->FindClass("com/androdos/host/HostKeypad");if(!keypad)return false;
    keypad_press=env->GetStaticMethodID(keypad,"press","(II)J");if(!keypad_press)return false;
    keypad_enter=env->GetStaticMethodID(keypad,"enter","()J");if(!keypad_enter)return false;
    keypad_class=static_cast<jclass>(env->NewGlobalRef(keypad));env->DeleteLocalRef(keypad);return keypad_class!=nullptr;
}

bool AndroDosRegisterFrameworkInput(JNIEnv* env) {
    if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return false;
    auto receiver=env->FindClass("android/view/InputEventReceiver");if(!receiver)return false;
    dispatch_input_event=env->GetMethodID(receiver,"dispatchInputEvent","(ILandroid/view/InputEvent;)V");
    on_focus_event=env->GetMethodID(receiver,"onFocusEvent","(Z)V");env->DeleteLocalRef(receiver);
    auto key=env->FindClass("android/view/KeyEvent");if(!key)return false;
    key_class=static_cast<jclass>(env->NewGlobalRef(key));env->DeleteLocalRef(key);if(!key_class)return false;
    key_obtain=env->GetStaticMethodID(key_class,"obtain","(IJJIIIIIIIII[BLjava/lang/String;)Landroid/view/KeyEvent;");if(!key_obtain)return false;
    auto queue=env->FindClass("android/os/MessageQueue");if(!queue)return false;
    queue_ptr=env->GetFieldID(queue,"mPtr","J");env->DeleteLocalRef(queue);
    auto reference=env->FindClass("java/lang/ref/Reference");if(!reference)return false;
    reference_get=env->GetMethodID(reference,"get","()Ljava/lang/Object;");env->DeleteLocalRef(reference);
    if(!dispatch_input_event || !on_focus_event || !queue_ptr || !reference_get)return false;
    return bind(env,"android/view/InputChannel",channel_methods) && bind(env,"android/view/InputEventReceiver",receiver_methods);
}
