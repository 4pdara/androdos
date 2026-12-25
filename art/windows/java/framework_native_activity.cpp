// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Activities written in native code: the natives of android.app.NativeActivity
// and android.view.InputQueue, and the parts of libandroid.so such code uses:
// ANativeActivity_*, AInputQueue_*, AInputEvent_*, AKeyEvent_*, AMotionEvent_*
// and ASensor*. They follow the original core/jni android_app_NativeActivity.cpp
// and android_view_InputQueue.cpp and native/android input.cpp and sensor.cpp:
// the same callbacks at the same points, on the same threads.
//
// - The app's library is the ELF the class loader found, opened as
//   System.loadLibrary opens it; its callbacks are System V functions and get
//   the System V JNIEnv and JavaVM (app_native.cpp).
// - Where the original posts work to the main thread through a pipe, this
//   adds an event source to that thread's MessageQueue (framework_queue.cpp).
// - An InputQueue wakes the app's ALooper through an eventfd of the app's own
//   system call layer; input events are copies the queue owns until the app
//   finishes them.
// - There are no sensors, as Java's SensorManager says (framework_trace.cpp):
//   the lists are empty, and an event queue never has events.
#include <windows.h>
#include <dlfcn.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "app_native.h"
#include "bionic_runtime.hpp"
#include "framework_motion.h"
#include "guest_arm32.hpp"

#define SYSV __attribute__((sysv_abi))
uint64_t AndroDosQueueAddSource(jlong,HANDLE,void (*)(JNIEnv*,void*),void*);
void AndroDosQueueRemoveSource(jlong,uint64_t);
extern "C" SYSV JNIEnv* adr_shadow_env(JNIEnv*);
extern "C" SYSV JavaVM* adr_shadow_vm(JavaVM*);
extern "C" void AndroDosAppElfEnterThread() noexcept;

// The NDK's opaque input event: a copy of a KeyEvent or a MotionEvent.
struct AInputEvent {
    struct Key {int32_t device=0,source=0,action=0,flags=0,code=0,scan=0,meta=0,repeat=0;int64_t down=0,time=0;} key;
    std::unique_ptr<androdos::input::MotionEvent> motion;  // null for a key event
};

namespace {
namespace in = androdos::input;
constexpr int32_t kTypeKey=1,kTypeMotion=2;                 // AINPUT_EVENT_TYPE_*
constexpr int32_t kKeyPreDispatch=0x20000000;               // AKEY_EVENT_FLAG_PREDISPATCH
constexpr int32_t kMotionPrivateFlags=0x80|0x100;           // AMOTION_EVENT_PRIVATE_FLAG_MASK
constexpr int32_t kWouldBlock=-11,kBadValue=-22,kInvalidOperation=-38;
constexpr int kLooperInput=1;                               // ALOOPER_EVENT_INPUT

int event_descriptor() {return static_cast<int>(adr_bionic::host_syscall(290,0,0x800|0x80000));}  // eventfd2(0, EFD_NONBLOCK|EFD_CLOEXEC)
void descriptor_signal(int fd){const uint64_t one=1;adr_bionic::host_syscall(1,fd,reinterpret_cast<int64_t>(&one),8);}
void descriptor_drain(int fd){uint64_t value=0;adr_bionic::host_syscall(0,fd,reinterpret_cast<int64_t>(&value),8);}
void descriptor_close(int fd){if(fd>=0)adr_bionic::host_syscall(3,fd);}
jlong queue_id(JNIEnv* env,jobject message_queue) {
    static jfieldID field=nullptr;
    if(!message_queue)return 0;
    if(!field) {
        auto type=env->FindClass("android/os/MessageQueue");if(!type)return 0;
        field=env->GetFieldID(type,"mPtr","J");env->DeleteLocalRef(type);if(!field)return 0;
    }
    return env->GetLongField(message_queue,field);
}
std::string text(JNIEnv* env,jstring value) {
    const char* chars=value?env->GetStringUTFChars(value,nullptr):nullptr;std::string result=chars?chars:"";
    if(chars)env->ReleaseStringUTFChars(value,chars);
    return result;
}
void throw_runtime(JNIEnv* env,const char* message) {
    if(auto type=env->FindClass("java/lang/RuntimeException")){env->ThrowNew(type,message);env->DeleteLocalRef(type);}
}
// Work for a MessageQueue's thread: run(env) is called there inside pollOnce,
// once for each time it is signaled.
struct MainWork {
    jlong queue=0;HANDLE event=nullptr;uint64_t source=0;
    bool start(jlong id,void (*run)(JNIEnv*,void*),void* context) {
        queue=id;event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(event)source=AndroDosQueueAddSource(queue,event,run,context);
        return source!=0;
    }
    void signal(){if(event)SetEvent(event);}
    ~MainWork(){if(source)AndroDosQueueRemoveSource(queue,source);if(event)CloseHandle(event);}
};

// ------------------------------------------------------------ InputQueue ---
struct {jmethodID finish=nullptr,native_ptr=nullptr,referent=nullptr;} input_queue_class;
struct InputQueue {
    jobject weak=nullptr;int descriptor=-1;MainWork work;
    std::mutex lock;std::vector<void*> loopers;
    std::deque<AInputEvent*> pending;std::deque<std::pair<AInputEvent*,bool>> finished;
    ~InputQueue() {
        descriptor_close(descriptor);
        for(auto* event:pending)delete event;
        for(auto& row:finished)delete row.first;
    }
    void detach() {
        std::lock_guard<std::mutex> hold(lock);
        for(void* looper:loopers)AndroDosAppLooperRemoveFd(looper,descriptor);
        loopers.clear();
    }
    void enqueue(AInputEvent* event) {
        std::lock_guard<std::mutex> hold(lock);pending.push_back(event);
        if(pending.size()==1)descriptor_signal(descriptor);
    }
    void finish(AInputEvent* event,bool handled) {
        {std::lock_guard<std::mutex> hold(lock);finished.emplace_back(event,handled);if(finished.size()!=1)return;}
        work.signal();
    }
};
// The live queues: the app may still hold a pointer when Java disposes one.
std::mutex input_queues_lock;std::map<void*,std::shared_ptr<InputQueue>> input_queues;
std::shared_ptr<InputQueue> input_queue(void* pointer) {
    std::lock_guard<std::mutex> hold(input_queues_lock);
    const auto it=input_queues.find(pointer);return it==input_queues.end()?nullptr:it->second;
}
// InputQueue::handleMessage(MSG_FINISH_INPUT), on the queue's thread.
void deliver_finished(JNIEnv* env,void* context) {
    const auto queue=input_queue(context);if(!queue)return;
    auto object=env->CallObjectMethod(queue->weak,input_queue_class.referent);
    if(env->ExceptionCheck() || !object)return;
    for(;;) {
        std::pair<AInputEvent*,bool> row;
        {std::lock_guard<std::mutex> hold(queue->lock);if(queue->finished.empty())break;row=queue->finished.front();queue->finished.pop_front();}
        env->CallVoidMethod(object,input_queue_class.finish,static_cast<jlong>(reinterpret_cast<uintptr_t>(row.first)),static_cast<jboolean>(row.second));
        delete row.first;
        if(env->ExceptionCheck()){queue->work.signal();break;}  // thrown from nativePollOnce; the rest after it
    }
    env->DeleteLocalRef(object);
}
jlong input_queue_init(JNIEnv* env,jclass,jobject weak,jobject message_queue) {
    const jlong id=queue_id(env,message_queue);
    if(!id){throw_runtime(env,"MessageQueue is not initialized.");return 0;}
    auto queue=std::make_shared<InputQueue>();
    queue->descriptor=event_descriptor();queue->weak=env->NewGlobalRef(weak);
    {std::lock_guard<std::mutex> hold(input_queues_lock);input_queues.emplace(queue.get(),queue);}
    if(queue->descriptor<0 || !queue->weak || !queue->work.start(id,&deliver_finished,queue.get())) {
        {std::lock_guard<std::mutex> hold(input_queues_lock);input_queues.erase(queue.get());}
        if(queue->weak)env->DeleteGlobalRef(queue->weak);
        throw_runtime(env,"InputQueue failed to initialize");return 0;
    }
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(queue.get()));
}
void* pointer(jlong value){return reinterpret_cast<void*>(static_cast<uintptr_t>(value));}
void input_queue_dispose(JNIEnv* env,jclass,jlong ptr) {
    const auto queue=input_queue(pointer(ptr));if(!queue)return;
    queue->detach();
    {std::lock_guard<std::mutex> hold(input_queues_lock);input_queues.erase(queue.get());}
    env->DeleteGlobalRef(queue->weak);
}
struct {jfieldID device,source,meta,action,code,scan,repeat,flags,down,time;} key_class{};
bool key_from_java(JNIEnv* env,jobject object,AInputEvent::Key& key) {
    if(!object)return false;
    key.device=env->GetIntField(object,key_class.device);key.source=env->GetIntField(object,key_class.source);
    key.meta=env->GetIntField(object,key_class.meta);key.action=env->GetIntField(object,key_class.action);
    key.code=env->GetIntField(object,key_class.code);key.scan=env->GetIntField(object,key_class.scan);
    key.repeat=env->GetIntField(object,key_class.repeat);key.flags=env->GetIntField(object,key_class.flags);
    key.down=env->GetLongField(object,key_class.down);key.time=env->GetLongField(object,key_class.time);
    return true;
}
jlong send_event(const std::shared_ptr<InputQueue>& queue,std::unique_ptr<AInputEvent> event) {
    auto* raw=event.release();queue->enqueue(raw);
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(raw));
}
jlong input_queue_send_key(JNIEnv* env,jclass,jlong ptr,jobject object,jboolean predispatch) {
    const auto queue=input_queue(pointer(ptr));auto event=std::make_unique<AInputEvent>();
    if(!queue || !key_from_java(env,object,event->key)){throw_runtime(env,"Could not obtain the KeyEvent or its InputQueue.");return -1;}
    if(predispatch)event->key.flags|=kKeyPreDispatch;
    return send_event(queue,std::move(event));
}
jlong input_queue_send_motion(JNIEnv* env,jclass,jlong ptr,jobject object) {
    const auto queue=input_queue(pointer(ptr));const auto* original=in::native_event(env,object);
    if(!queue || !original){throw_runtime(env,"Could not obtain MotionEvent pointer.");return -1;}
    auto event=std::make_unique<AInputEvent>();event->motion=std::make_unique<in::MotionEvent>(*original);
    return send_event(queue,std::move(event));
}
JNINativeMethod input_queue_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeInit","(Ljava/lang/ref/WeakReference;Landroid/os/MessageQueue;)J",input_queue_init),
    MAKE_JNI_NATIVE_METHOD("nativeDispose","(J)V",input_queue_dispose),
    MAKE_JNI_NATIVE_METHOD("nativeSendKeyEvent","(JLandroid/view/KeyEvent;Z)J",input_queue_send_key),
    MAKE_JNI_NATIVE_METHOD("nativeSendMotionEvent","(JLandroid/view/MotionEvent;)J",input_queue_send_motion)
};

// --- AInputQueue_*
SYSV void queue_attach_looper(void* q,void* looper,int ident,void* callback,void* data) {
    const auto queue=input_queue(q);if(!queue || !looper)return;
    std::lock_guard<std::mutex> hold(queue->lock);
    for(void* attached:queue->loopers)if(attached==looper)return;
    if(AndroDosAppLooperAddFd(looper,queue->descriptor,ident,kLooperInput,callback,data)>0)queue->loopers.push_back(looper);
}
SYSV void queue_detach_looper(void* q){if(const auto queue=input_queue(q))queue->detach();}
SYSV int32_t queue_has_events(void* q) {
    const auto queue=input_queue(q);if(!queue)return 0;
    std::lock_guard<std::mutex> hold(queue->lock);return !queue->pending.empty();
}
SYSV int32_t queue_get_event(void* q,AInputEvent** out) {
    *out=nullptr;const auto queue=input_queue(q);if(!queue)return kWouldBlock;
    std::lock_guard<std::mutex> hold(queue->lock);
    if(!queue->pending.empty()){*out=queue->pending.front();queue->pending.pop_front();}
    if(queue->pending.empty())descriptor_drain(queue->descriptor);
    return *out?0:kWouldBlock;
}
SYSV void queue_finish_event(void* q,AInputEvent* event,int handled) {
    if(!event)return;
    if(const auto queue=input_queue(q))queue->finish(event,handled!=0);
    else delete event;  // Java's side is gone
}
SYSV int32_t queue_pre_dispatch(void* q,AInputEvent* event) {
    if(!event || event->motion || !(event->key.flags&kKeyPreDispatch))return 0;
    queue_finish_event(q,event,0);return 1;
}
SYSV void* queue_from_java(JNIEnv* env,jobject object) {
    env=AndroDosAppRealEnv(env);
    return object?pointer(env->CallLongMethod(object,input_queue_class.native_ptr)):nullptr;
}

// --- AInputEvent_*, AKeyEvent_*
SYSV int32_t event_type(const AInputEvent* e){return e->motion?kTypeMotion:kTypeKey;}
SYSV int32_t event_device(const AInputEvent* e){return e->motion?e->motion->device_id:e->key.device;}
SYSV int32_t event_source(const AInputEvent* e){return e->motion?static_cast<int32_t>(e->motion->source):e->key.source;}
SYSV void event_release(const AInputEvent* e){delete e;}
SYSV int32_t key_action(const AInputEvent* e){return e->key.action;}
SYSV int32_t key_flags(const AInputEvent* e){return e->key.flags;}
SYSV int32_t key_code(const AInputEvent* e){return e->key.code;}
SYSV int32_t key_scan(const AInputEvent* e){return e->key.scan;}
SYSV int32_t key_meta(const AInputEvent* e){return e->key.meta;}
SYSV int32_t key_repeat(const AInputEvent* e){return e->key.repeat;}
SYSV int64_t key_down(const AInputEvent* e){return e->key.down;}  // nanoseconds, as Java keeps them
SYSV int64_t key_time(const AInputEvent* e){return e->key.time;}
SYSV const AInputEvent* key_from(JNIEnv* env,jobject object) {
    env=AndroDosAppRealEnv(env);auto event=std::make_unique<AInputEvent>();
    return key_from_java(env,object,event->key)?event.release():nullptr;
}

// --- AMotionEvent_*
SYSV int32_t motion_action(const AInputEvent* e){return e->motion->action;}
SYSV int32_t motion_flags(const AInputEvent* e){return e->motion->flags&~kMotionPrivateFlags;}
SYSV int32_t motion_meta(const AInputEvent* e){return e->motion->meta_state;}
SYSV int32_t motion_buttons(const AInputEvent* e){return e->motion->button_state;}
SYSV int32_t motion_action_button(const AInputEvent* e){return e->motion->action_button;}
SYSV int32_t motion_edges(const AInputEvent* e){return e->motion->edge_flags;}
SYSV int32_t motion_classification(const AInputEvent* e){return e->motion->classification;}
SYSV int64_t motion_down(const AInputEvent* e){return e->motion->down_time;}
SYSV int64_t motion_time(const AInputEvent* e){return e->motion->sample_times.empty()?0:e->motion->sample_times.back();}
SYSV int64_t motion_history_time(const AInputEvent* e,size_t h){return h<e->motion->sample_times.size()?e->motion->sample_times[h]:0;}
SYSV float motion_x_offset(const AInputEvent* e){return e->motion->transform.tx();}
SYSV float motion_y_offset(const AInputEvent* e){return e->motion->transform.ty();}
SYSV float motion_x_precision(const AInputEvent* e){return e->motion->x_precision;}
SYSV float motion_y_precision(const AInputEvent* e){return e->motion->y_precision;}
SYSV size_t motion_pointers(const AInputEvent* e){return e->motion->pointer_count();}
SYSV size_t motion_history(const AInputEvent* e){return e->motion->history_size();}
// An index outside the event is undefined on Android; here it reads as no pointer.
SYSV int32_t motion_pointer_id(const AInputEvent* e,size_t p){return p<e->motion->pointer_count()?e->motion->pointers[p].id:-1;}
SYSV int32_t motion_tool(const AInputEvent* e,size_t p){return p<e->motion->pointer_count()?e->motion->pointers[p].tool_type:0;}
float axis_at(const AInputEvent* e,int32_t axis,size_t p,size_t h,bool raw) {
    const auto& m=*e->motion;
    if(p>=m.pointer_count() || (h+1)*m.pointer_count()>m.samples.size())return 0;
    return raw?in::raw_axis_value(m,axis,p,h):in::axis_value(m,axis,p,h);
}
SYSV float motion_axis(const AInputEvent* e,int32_t axis,size_t p){return axis_at(e,axis,p,e->motion->history_size(),false);}
SYSV float motion_history_axis(const AInputEvent* e,int32_t axis,size_t p,size_t h){return axis_at(e,axis,p,h,false);}
// AMOTION_EVENT_AXIS_* of the named getters.
template<int32_t Axis,bool Raw=false>SYSV float motion_get(const AInputEvent* e,size_t p){return axis_at(e,Axis,p,e->motion->history_size(),Raw);}
template<int32_t Axis,bool Raw=false>SYSV float motion_get_history(const AInputEvent* e,size_t p,size_t h){return axis_at(e,Axis,p,h,Raw);}
SYSV const AInputEvent* motion_from(JNIEnv* env,jobject object) {
    env=AndroDosAppRealEnv(env);const auto* original=in::native_event(env,object);if(!original)return nullptr;
    auto event=std::make_unique<AInputEvent>();event->motion=std::make_unique<in::MotionEvent>(*original);return event.release();
}

// -------------------------------------------------------- NativeActivity ---
struct ARect {int32_t left,top,right,bottom;};
struct Activity;
// ANativeActivityCallbacks and ANativeActivity (android/native_activity.h).
struct Callbacks {
    void (SYSV* onStart)(Activity*);
    void (SYSV* onResume)(Activity*);
    void* (SYSV* onSaveInstanceState)(Activity*,size_t*);
    void (SYSV* onPause)(Activity*);
    void (SYSV* onStop)(Activity*);
    void (SYSV* onDestroy)(Activity*);
    void (SYSV* onWindowFocusChanged)(Activity*,int);
    void (SYSV* onNativeWindowCreated)(Activity*,ANativeWindow*);
    void (SYSV* onNativeWindowResized)(Activity*,ANativeWindow*);
    void (SYSV* onNativeWindowRedrawNeeded)(Activity*,ANativeWindow*);
    void (SYSV* onNativeWindowDestroyed)(Activity*,ANativeWindow*);
    void (SYSV* onInputQueueCreated)(Activity*,void*);
    void (SYSV* onInputQueueDestroyed)(Activity*,void*);
    void (SYSV* onContentRectChanged)(Activity*,const ARect*);
    void (SYSV* onConfigurationChanged)(Activity*);
    void (SYSV* onLowMemory)(Activity*);
};
struct Activity {
    Callbacks* callbacks;JavaVM* vm;JNIEnv* env;jobject clazz;
    const char* internalDataPath;const char* externalDataPath;int32_t sdkVersion;void* instance;
    void* assetManager;const char* obbPath;
};
constexpr int kCallbacks=16;
// What a 32-bit library holds instead (guest_arm32.hpp). It writes its callbacks and `instance` there.
struct Activity32 {
    uint32_t callbacks,vm,env,clazz,internal_path,external_path;int32_t sdk;uint32_t instance,assets,obb_path;
    uint32_t functions[kCallbacks];
    uint32_t saved_size;ARect rect;
};
// The callbacks' signatures, in order. The activity is always the 32-bit one ('p').
constexpr const char* kCallbackSignatures[kCallbacks]={"vp","vp","ppp","vp","vp","vp","vpi","vpo","vpo","vpo","vpo","vpo","vpo","vpp","vp","vp"};
static_assert(offsetof(Activity32,instance)==28 && offsetof(Activity32,obb_path)==36);
static_assert(sizeof(Callbacks)==kCallbacks*8 && offsetof(Activity,instance)==56 && sizeof(Activity)==80);
using CreateFunction=void (SYSV*)(Activity*,void*,size_t);
enum Command {kFinish=1,kWindowFormat,kWindowFlags,kShowInput,kHideInput};
struct Work {Command command;int32_t a,b;};
struct NativeCode : Activity {
    Callbacks table{};std::string internal_path,external_path,obb_path;
    jobject java_assets=nullptr;ANativeWindow* window=nullptr;int32_t width=0,height=0;
    MainWork work;std::mutex lock;std::deque<Work> commands;
    Activity32* guest=nullptr;
    // What the library's callbacks are given.
    Activity* shown(){return guest?reinterpret_cast<Activity*>(guest):this;}
    void set_window(ANativeWindow* next){AndroDosAppWindowRelease(window);window=next;}
};
struct {jmethodID finish=nullptr,window_flags=nullptr,window_format=nullptr,show_ime=nullptr,hide_ime=nullptr;} activity_class;
thread_local char activity_error[512];  // getDlError asks on the same thread

bool activity_methods_ready(JNIEnv* env) {
    if(activity_class.finish)return true;
    auto type=env->FindClass("android/app/NativeActivity");if(!type)return false;
    activity_class.window_flags=env->GetMethodID(type,"setWindowFlags","(II)V");
    activity_class.window_format=activity_class.window_flags?env->GetMethodID(type,"setWindowFormat","(I)V"):nullptr;
    activity_class.show_ime=activity_class.window_format?env->GetMethodID(type,"showIme","(I)V"):nullptr;
    activity_class.hide_ime=activity_class.show_ime?env->GetMethodID(type,"hideIme","(I)V"):nullptr;
    activity_class.finish=activity_class.hide_ime?env->GetMethodID(type,"finish","()V"):nullptr;
    env->DeleteLocalRef(type);return activity_class.finish!=nullptr;
}
// mainWorkCallback: one request of ANativeActivity_* for each wait of the main
// thread; an exception leaves nativePollOnce.
void run_command(JNIEnv* env,void* context) {
    auto* code=static_cast<NativeCode*>(context);Work next{};
    {
        std::lock_guard<std::mutex> hold(code->lock);
        if(code->commands.empty())return;
        next=code->commands.front();code->commands.pop_front();
        if(!code->commands.empty())code->work.signal();
    }
    switch(next.command) {
    case kFinish:env->CallVoidMethod(code->clazz,activity_class.finish);break;
    case kWindowFormat:env->CallVoidMethod(code->clazz,activity_class.window_format,next.a);break;
    case kWindowFlags:env->CallVoidMethod(code->clazz,activity_class.window_flags,next.a,next.b);break;
    case kShowInput:env->CallVoidMethod(code->clazz,activity_class.show_ime,next.a);break;
    case kHideInput:env->CallVoidMethod(code->clazz,activity_class.hide_ime,next.a);break;
    }
}
void post_command(Activity* activity,Command command,int32_t a=0,int32_t b=0) {
    if(!activity)return;
    auto* code=static_cast<NativeCode*>(activity);
    {std::lock_guard<std::mutex> hold(code->lock);code->commands.push_back(Work{command,a,b});}
    code->work.signal();
}
SYSV void activity_finish(Activity* a){post_command(a,kFinish);}
SYSV void activity_window_format(Activity* a,int32_t format){post_command(a,kWindowFormat,format);}
SYSV void activity_window_flags(Activity* a,uint32_t add,uint32_t remove) {
    post_command(a,kWindowFlags,static_cast<int32_t>(add),static_cast<int32_t>(add|remove));
}
SYSV void activity_show_input(Activity* a,uint32_t flags){post_command(a,kShowInput,static_cast<int32_t>(flags));}
SYSV void activity_hide_input(Activity* a,uint32_t flags){post_command(a,kHideInput,static_cast<int32_t>(flags));}

// ---- a 32-bit library's activity
std::mutex guests_lock;std::unordered_map<uint32_t,NativeCode*>& guests=*new std::unordered_map<uint32_t,NativeCode*>;
bool make_guest(JNIEnv* env,JavaVM* vm,NativeCode* code) {
    // Not given back: a thread of the library may still look at it after onDestroy.
    auto* g=static_cast<Activity32*>(adr_arm32::low_reserve(sizeof(Activity32),MEM_COMMIT,PAGE_READWRITE));if(!g)return false;
    const AndroDosGuestJni jni=AndroDosGuestJniOf(vm,env,env->NewGlobalRef(code->clazz));
    const auto address=[](const void* p){return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));};
    *g={};g->callbacks=address(g->functions);g->vm=jni.vm;g->env=jni.env;g->clazz=jni.object;
    g->internal_path=adr_arm32::guest_string(code->internalDataPath);g->external_path=adr_arm32::guest_string(code->externalDataPath);g->obb_path=adr_arm32::guest_string(code->obbPath);
    g->sdk=code->sdkVersion;g->assets=adr_arm32::handle_of(code->assetManager);
    code->guest=g;std::lock_guard<std::mutex> guard(guests_lock);guests[address(g)]=code;return true;
}
// The callbacks as they are now: a library may set them at any time.
void read_guest(NativeCode* code) {
    if(!code->guest)return;
    auto* table=reinterpret_cast<void**>(&code->table);
    for(int i=0;i<kCallbacks;++i)table[i]=adr_arm32::host_pointer(code->guest->functions[i],kCallbackSignatures[i]);
}

void destroy_code(JNIEnv* env,NativeCode* code) {
    AndroDosAppElfEnterThread();read_guest(code);
    if(code->table.onDestroy)code->table.onDestroy(code->shown());
    if(code->guest) {
        AndroDosGuestJniForget(env,code->guest->clazz);
        std::lock_guard<std::mutex> guard(guests_lock);guests.erase(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(code->guest)));
    }
    if(code->clazz)env->DeleteGlobalRef(code->clazz);
    if(code->java_assets)env->DeleteGlobalRef(code->java_assets);
    code->set_window(nullptr);
    delete code;  // the library stays loaded, as on Android
}
jlong load_failed(const char* path,const char* reason) {
    std::snprintf(activity_error,sizeof(activity_error),"%s",reason?reason:"unknown error");
    std::fprintf(stderr,"ANDRODOS_NATIVE_ACTIVITY failed %s: %s\n",path,activity_error);std::fflush(stderr);
    return 0;
}
jlong load_native_code(JNIEnv* env,jobject self,jstring path,jstring function,jobject message_queue,jstring internal_dir,jstring obb_dir,
        jstring external_dir,jint sdk,jobject assets,jbyteArray saved,jobject /*class loader*/,jstring /*library path*/) {
    const std::string file=text(env,path),name=text(env,function);
    if(!activity_methods_ready(env))return 0;
    // One library per file in the process: an earlier System.loadLibrary's too.
    void* library=dlopen(file.c_str(),RTLD_NOW);
    if(!library)return load_failed(file.c_str(),dlerror());
    void* entry=dlsym(library,name.c_str());
    if(!entry)return load_failed(file.c_str(),dlerror());
    const jlong queue=queue_id(env,message_queue);
    if(!queue)return load_failed(file.c_str(),"Unable to retrieve native MessageQueue");
    auto* code=new NativeCode{};
    JavaVM* vm=nullptr;
    if(!code->work.start(queue,&run_command,code) || env->GetJavaVM(&vm)!=JNI_OK) {
        delete code;return load_failed(file.c_str(),"NativeActivity cannot join the main thread's MessageQueue");
    }
    AndroDosAppElfEnterThread();
    code->callbacks=&code->table;code->vm=adr_shadow_vm(vm);code->env=adr_shadow_env(env);code->clazz=env->NewGlobalRef(self);
    code->internal_path=text(env,internal_dir);code->external_path=text(env,external_dir);code->obb_path=text(env,obb_dir);
    code->internalDataPath=code->internal_path.c_str();code->externalDataPath=code->external_path.c_str();code->obbPath=code->obb_path.c_str();
    code->sdkVersion=sdk;code->java_assets=env->NewGlobalRef(assets);code->assetManager=AndroDosAppAssetManager(env,assets);
    jbyte* state=saved?env->GetByteArrayElements(saved,nullptr):nullptr;
    const size_t size=state?static_cast<size_t>(env->GetArrayLength(saved)):0;
    std::fprintf(stderr,"ANDRODOS_NATIVE_ACTIVITY create %s state=%zu\n",name.c_str(),size);std::fflush(stderr);
    if(adr_arm32::active()) {
        // The state is read during the call only, and must lie where the library can read it.
        void* copy=size?adr_arm32::low_reserve(size,MEM_COMMIT,PAGE_READWRITE):nullptr;if(copy)std::memcpy(copy,state,size);
        const auto create=reinterpret_cast<CreateFunction>(adr_arm32::host_pointer(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(entry)),"vppu"));
        if(make_guest(env,vm,code))create(code->shown(),copy,copy?size:0);
        if(copy)VirtualFree(copy,0,MEM_RELEASE);
    } else reinterpret_cast<CreateFunction>(entry)(code,state,size);
    if(state)env->ReleaseByteArrayElements(saved,state,JNI_ABORT);
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(code));
}
jstring get_dl_error(JNIEnv* env,jobject){auto result=env->NewStringUTF(activity_error);activity_error[0]=0;return result;}
NativeCode* native_code(jlong handle) {
    if(handle)AndroDosAppElfEnterThread();
    auto* code=static_cast<NativeCode*>(pointer(handle));if(code)read_guest(code);
    return code;
}
void unload_native_code(JNIEnv* env,jobject,jlong handle){if(auto* code=native_code(handle))destroy_code(env,code);}
template<void (SYSV* Callbacks::*Member)(Activity*)>void on_event(JNIEnv*,jobject,jlong handle) {
    auto* code=native_code(handle);if(code && code->table.*Member)(code->table.*Member)(code->shown());
}
jbyteArray on_save_instance_state(JNIEnv* env,jobject,jlong handle) {
    auto* code=native_code(handle);if(!code || !code->table.onSaveInstanceState)return nullptr;
    size_t size=0;if(code->guest)code->guest->saved_size=0;
    void* state=code->table.onSaveInstanceState(code->shown(),code->guest?reinterpret_cast<size_t*>(&code->guest->saved_size):&size);jbyteArray array=nullptr;
    if(code->guest)size=code->guest->saved_size;
    if(state && size>0 && size<=INT32_MAX && (array=env->NewByteArray(static_cast<jsize>(size))))
        env->SetByteArrayRegion(array,0,static_cast<jsize>(size),static_cast<const jbyte*>(state));
    AndroDosAppFree(state);  // malloc'd by the app
    return array;
}
void on_focus(JNIEnv*,jobject,jlong handle,jboolean focused) {
    auto* code=native_code(handle);if(code && code->table.onWindowFocusChanged)code->table.onWindowFocusChanged(code->shown(),focused?1:0);
}
void on_surface_created(JNIEnv* env,jobject,jlong handle,jobject surface) {
    auto* code=native_code(handle);if(!code)return;
    code->set_window(AndroDosAppWindowFromSurface(env,surface));
    if(code->window && code->table.onNativeWindowCreated)code->table.onNativeWindowCreated(code->shown(),code->window);
}
void on_surface_changed(JNIEnv* env,jobject,jlong handle,jobject surface,jint,jint,jint) {
    auto* code=native_code(handle);if(!code)return;
    if(!AndroDosAppWindowIsSurface(env,code->window,surface)) {
        ANativeWindow* next=AndroDosAppWindowFromSurface(env,surface);
        if(!code->window && !next)return;
        if(code->window && code->table.onNativeWindowDestroyed)code->table.onNativeWindowDestroyed(code->shown(),code->window);
        code->set_window(next);
        if(!next)return;
        if(code->table.onNativeWindowCreated)code->table.onNativeWindowCreated(code->shown(),next);
        AndroDosAppWindowSize(next,&code->width,&code->height);return;
    }
    int32_t width=0,height=0;AndroDosAppWindowSize(code->window,&width,&height);
    if(width==code->width && height==code->height)return;
    code->width=width;code->height=height;
    if(code->table.onNativeWindowResized)code->table.onNativeWindowResized(code->shown(),code->window);
}
void on_surface_redraw(JNIEnv*,jobject,jlong handle,jobject) {
    auto* code=native_code(handle);if(code && code->window && code->table.onNativeWindowRedrawNeeded)code->table.onNativeWindowRedrawNeeded(code->shown(),code->window);
}
void on_surface_destroyed(JNIEnv*,jobject,jlong handle) {
    auto* code=native_code(handle);if(!code)return;
    if(code->window && code->table.onNativeWindowDestroyed)code->table.onNativeWindowDestroyed(code->shown(),code->window);
    code->set_window(nullptr);
}
void on_input_created(JNIEnv*,jobject,jlong handle,jlong queue) {
    auto* code=native_code(handle);if(code && code->table.onInputQueueCreated)code->table.onInputQueueCreated(code->shown(),pointer(queue));
}
void on_input_destroyed(JNIEnv*,jobject,jlong handle,jlong queue) {
    auto* code=native_code(handle);if(code && code->table.onInputQueueDestroyed)code->table.onInputQueueDestroyed(code->shown(),pointer(queue));
}
void on_content_rect(JNIEnv*,jobject,jlong handle,jint x,jint y,jint w,jint h) {
    auto* code=native_code(handle);if(!code || !code->table.onContentRectChanged)return;
    const ARect rect{x,y,x+w,y+h};
    if(code->guest)code->guest->rect=rect;
    code->table.onContentRectChanged(code->shown(),code->guest?&code->guest->rect:&rect);
}
JNINativeMethod activity_methods[]={
    MAKE_JNI_NATIVE_METHOD("loadNativeCode","(Ljava/lang/String;Ljava/lang/String;Landroid/os/MessageQueue;Ljava/lang/String;Ljava/lang/String;"
        "Ljava/lang/String;ILandroid/content/res/AssetManager;[BLjava/lang/ClassLoader;Ljava/lang/String;)J",load_native_code),
    MAKE_JNI_NATIVE_METHOD("getDlError","()Ljava/lang/String;",get_dl_error),
    MAKE_JNI_NATIVE_METHOD("unloadNativeCode","(J)V",unload_native_code),
    MAKE_JNI_NATIVE_METHOD("onStartNative","(J)V",on_event<&Callbacks::onStart>),
    MAKE_JNI_NATIVE_METHOD("onResumeNative","(J)V",on_event<&Callbacks::onResume>),
    MAKE_JNI_NATIVE_METHOD("onSaveInstanceStateNative","(J)[B",on_save_instance_state),
    MAKE_JNI_NATIVE_METHOD("onPauseNative","(J)V",on_event<&Callbacks::onPause>),
    MAKE_JNI_NATIVE_METHOD("onStopNative","(J)V",on_event<&Callbacks::onStop>),
    MAKE_JNI_NATIVE_METHOD("onConfigurationChangedNative","(J)V",on_event<&Callbacks::onConfigurationChanged>),
    MAKE_JNI_NATIVE_METHOD("onLowMemoryNative","(J)V",on_event<&Callbacks::onLowMemory>),
    MAKE_JNI_NATIVE_METHOD("onWindowFocusChangedNative","(JZ)V",on_focus),
    MAKE_JNI_NATIVE_METHOD("onSurfaceCreatedNative","(JLandroid/view/Surface;)V",on_surface_created),
    MAKE_JNI_NATIVE_METHOD("onSurfaceChangedNative","(JLandroid/view/Surface;III)V",on_surface_changed),
    MAKE_JNI_NATIVE_METHOD("onSurfaceRedrawNeededNative","(JLandroid/view/Surface;)V",on_surface_redraw),
    MAKE_JNI_NATIVE_METHOD("onSurfaceDestroyedNative","(J)V",on_surface_destroyed),
    MAKE_JNI_NATIVE_METHOD("onInputQueueCreatedNative","(JJ)V",on_input_created),
    MAKE_JNI_NATIVE_METHOD("onInputQueueDestroyedNative","(JJ)V",on_input_destroyed),
    MAKE_JNI_NATIVE_METHOD("onContentRectChangedNative","(JIIII)V",on_content_rect)
};

// --------------------------------------------------------------- Sensors ---
struct SensorQueue {void* looper;int descriptor;};
char sensor_manager;
const void* const no_sensors[]={nullptr};
SYSV void* sensor_instance(){return &sensor_manager;}
SYSV void* sensor_instance_for(const char*){return &sensor_manager;}
SYSV int sensor_list(void* manager,const void* const** list) {
    if(!manager)return kBadValue;
    if(list)*list=no_sensors;return 0;
}
SYSV int64_t sensor_dynamic_list(void* manager,const void* const** list){return sensor_list(manager,list);}
SYSV const void* sensor_default(void*,int){return nullptr;}
SYSV const void* sensor_default_wake(void*,int,bool){return nullptr;}
SYSV void* sensor_create_queue(void* manager,void* looper,int ident,void* callback,void* data) {
    if(!manager || !looper)return nullptr;
    const int descriptor=event_descriptor();if(descriptor<0)return nullptr;
    AndroDosAppLooperAddFd(looper,descriptor,ident,kLooperInput,callback,data);
    return new SensorQueue{looper,descriptor};
}
SYSV int sensor_destroy_queue(void* manager,SensorQueue* queue) {
    if(!manager || !queue)return kBadValue;
    AndroDosAppLooperRemoveFd(queue->looper,queue->descriptor);descriptor_close(queue->descriptor);delete queue;return 0;
}
SYSV int sensor_shared_channel(void*,int,size_t){return kInvalidOperation;}
SYSV int sensor_buffer_channel(void*,const void*,size_t){return kInvalidOperation;}
SYSV void sensor_destroy_channel(void*,int){}
SYSV int sensor_direct_report(void*,const void*,int,int){return kInvalidOperation;}
// No sensor exists, so each of these can only be given none.
SYSV int sensor_register(SensorQueue*,const void*,int32_t,int64_t){return kBadValue;}
SYSV int sensor_enable(SensorQueue*,const void*){return kBadValue;}
SYSV int sensor_rate(SensorQueue*,const void*,int32_t){return kBadValue;}
SYSV int sensor_has_events(SensorQueue* queue){return queue?0:kBadValue;}
SYSV int64_t sensor_get_events(SensorQueue* queue,void* events,size_t){return queue && events?kWouldBlock:kBadValue;}
SYSV int sensor_additional_info(SensorQueue* queue,bool){return queue?0:kBadValue;}
SYSV const char* sensor_string(const void*){return nullptr;}
SYSV int sensor_invalid(const void*){return -1;}                // ASENSOR_TYPE_INVALID, AREPORTING_MODE_INVALID, ASENSOR_INVALID
SYSV int sensor_no_count(const void*){return INT32_MIN;}        // ASENSOR_DELAY_INVALID, ASENSOR_FIFO_COUNT_INVALID
SYSV float sensor_no_resolution(const void*){return std::nanf("");}  // ASENSOR_RESOLUTION_INVALID
SYSV bool sensor_false(const void*){return false;}
SYSV bool sensor_no_channel_type(const void*,int){return false;}
SYSV int sensor_no_rate(const void*){return 0;}                 // ASENSOR_DIRECT_RATE_STOP

struct Entry {const char* name;void* address;};
#define ENTRY(name,...) {name,reinterpret_cast<void*>(&__VA_ARGS__)}
#define AXIS(name,...) ENTRY("AMotionEvent_get" name,motion_get<__VA_ARGS__>),ENTRY("AMotionEvent_getHistorical" name,motion_get_history<__VA_ARGS__>)
const Entry kEntries[]={
    ENTRY("ANativeActivity_finish",activity_finish),ENTRY("ANativeActivity_setWindowFormat",activity_window_format),
    ENTRY("ANativeActivity_setWindowFlags",activity_window_flags),ENTRY("ANativeActivity_showSoftInput",activity_show_input),
    ENTRY("ANativeActivity_hideSoftInput",activity_hide_input),
    ENTRY("AInputQueue_attachLooper",queue_attach_looper),ENTRY("AInputQueue_detachLooper",queue_detach_looper),
    ENTRY("AInputQueue_hasEvents",queue_has_events),ENTRY("AInputQueue_getEvent",queue_get_event),
    ENTRY("AInputQueue_preDispatchEvent",queue_pre_dispatch),ENTRY("AInputQueue_finishEvent",queue_finish_event),
    ENTRY("AInputQueue_fromJava",queue_from_java),
    ENTRY("AInputEvent_getType",event_type),ENTRY("AInputEvent_getDeviceId",event_device),ENTRY("AInputEvent_getSource",event_source),
    ENTRY("AInputEvent_release",event_release),
    ENTRY("AKeyEvent_getAction",key_action),ENTRY("AKeyEvent_getFlags",key_flags),ENTRY("AKeyEvent_getKeyCode",key_code),
    ENTRY("AKeyEvent_getScanCode",key_scan),ENTRY("AKeyEvent_getMetaState",key_meta),ENTRY("AKeyEvent_getRepeatCount",key_repeat),
    ENTRY("AKeyEvent_getDownTime",key_down),ENTRY("AKeyEvent_getEventTime",key_time),ENTRY("AKeyEvent_fromJava",key_from),
    ENTRY("AMotionEvent_getAction",motion_action),ENTRY("AMotionEvent_getFlags",motion_flags),ENTRY("AMotionEvent_getMetaState",motion_meta),
    ENTRY("AMotionEvent_getButtonState",motion_buttons),ENTRY("AMotionEvent_getActionButton",motion_action_button),
    ENTRY("AMotionEvent_getEdgeFlags",motion_edges),ENTRY("AMotionEvent_getClassification",motion_classification),
    ENTRY("AMotionEvent_getDownTime",motion_down),ENTRY("AMotionEvent_getEventTime",motion_time),
    ENTRY("AMotionEvent_getHistoricalEventTime",motion_history_time),
    ENTRY("AMotionEvent_getXOffset",motion_x_offset),ENTRY("AMotionEvent_getYOffset",motion_y_offset),
    ENTRY("AMotionEvent_getXPrecision",motion_x_precision),ENTRY("AMotionEvent_getYPrecision",motion_y_precision),
    ENTRY("AMotionEvent_getPointerCount",motion_pointers),ENTRY("AMotionEvent_getPointerId",motion_pointer_id),
    ENTRY("AMotionEvent_getToolType",motion_tool),ENTRY("AMotionEvent_getHistorySize",motion_history),
    ENTRY("AMotionEvent_getAxisValue",motion_axis),ENTRY("AMotionEvent_getHistoricalAxisValue",motion_history_axis),
    ENTRY("AMotionEvent_fromJava",motion_from),
    AXIS("X",0),AXIS("Y",1),AXIS("RawX",0,true),AXIS("RawY",1,true),AXIS("Pressure",2),AXIS("Size",3),
    AXIS("TouchMajor",4),AXIS("TouchMinor",5),AXIS("ToolMajor",6),AXIS("ToolMinor",7),AXIS("Orientation",8),
    ENTRY("ASensorManager_getInstance",sensor_instance),ENTRY("ASensorManager_getInstanceForPackage",sensor_instance_for),
    ENTRY("ASensorManager_getSensorList",sensor_list),ENTRY("ASensorManager_getDynamicSensorList",sensor_dynamic_list),
    ENTRY("ASensorManager_getDefaultSensor",sensor_default),ENTRY("ASensorManager_getDefaultSensorEx",sensor_default_wake),
    ENTRY("ASensorManager_createEventQueue",sensor_create_queue),ENTRY("ASensorManager_destroyEventQueue",sensor_destroy_queue),
    ENTRY("ASensorManager_createSharedMemoryDirectChannel",sensor_shared_channel),
    ENTRY("ASensorManager_createHardwareBufferDirectChannel",sensor_buffer_channel),
    ENTRY("ASensorManager_destroyDirectChannel",sensor_destroy_channel),ENTRY("ASensorManager_configureDirectReport",sensor_direct_report),
    ENTRY("ASensorEventQueue_registerSensor",sensor_register),ENTRY("ASensorEventQueue_enableSensor",sensor_enable),
    ENTRY("ASensorEventQueue_disableSensor",sensor_enable),ENTRY("ASensorEventQueue_setEventRate",sensor_rate),
    ENTRY("ASensorEventQueue_hasEvents",sensor_has_events),ENTRY("ASensorEventQueue_getEvents",sensor_get_events),
    ENTRY("ASensorEventQueue_requestAdditionalInfoEvents",sensor_additional_info),
    ENTRY("ASensor_getName",sensor_string),ENTRY("ASensor_getVendor",sensor_string),ENTRY("ASensor_getStringType",sensor_string),
    ENTRY("ASensor_getType",sensor_invalid),ENTRY("ASensor_getReportingMode",sensor_invalid),ENTRY("ASensor_getHandle",sensor_invalid),
    ENTRY("ASensor_getMinDelay",sensor_no_count),ENTRY("ASensor_getFifoMaxEventCount",sensor_no_count),
    ENTRY("ASensor_getFifoReservedEventCount",sensor_no_count),ENTRY("ASensor_getResolution",sensor_no_resolution),
    ENTRY("ASensor_isWakeUpSensor",sensor_false),ENTRY("ASensor_isDirectChannelTypeSupported",sensor_no_channel_type),
    ENTRY("ASensor_getHighestDirectReportRateLevel",sensor_no_rate),
};
#undef AXIS
#undef ENTRY
}

void* AndroDosActivityOfGuest(uint32_t activity) {
    std::lock_guard<std::mutex> guard(guests_lock);const auto it=guests.find(activity);return it==guests.end()?nullptr:static_cast<Activity*>(it->second);
}
void* AndroDosNativeActivitySymbol(const char* name) {
    if(name)for(const auto& entry:kEntries)if(std::strcmp(entry.name,name)==0)return entry.address;
    return nullptr;
}
bool AndroDosRegisterFrameworkNativeActivity(JNIEnv* env) {
    auto activity=env->FindClass("android/app/NativeActivity");
    if(!activity || env->RegisterNatives(activity,activity_methods,sizeof(activity_methods)/sizeof(activity_methods[0]))!=JNI_OK)return false;
    env->DeleteLocalRef(activity);
    auto queue=env->FindClass("android/view/InputQueue");
    if(!queue || env->RegisterNatives(queue,input_queue_methods,sizeof(input_queue_methods)/sizeof(input_queue_methods[0]))!=JNI_OK)return false;
    input_queue_class.finish=env->GetMethodID(queue,"finishInputEvent","(JZ)V");
    input_queue_class.native_ptr=env->GetMethodID(queue,"getNativePtr","()J");
    env->DeleteLocalRef(queue);
    auto reference=env->FindClass("java/lang/ref/Reference");if(!reference)return false;
    input_queue_class.referent=env->GetMethodID(reference,"get","()Ljava/lang/Object;");env->DeleteLocalRef(reference);
    auto key=env->FindClass("android/view/KeyEvent");if(!key)return false;
    key_class={env->GetFieldID(key,"mDeviceId","I"),env->GetFieldID(key,"mSource","I"),env->GetFieldID(key,"mMetaState","I"),
        env->GetFieldID(key,"mAction","I"),env->GetFieldID(key,"mKeyCode","I"),env->GetFieldID(key,"mScanCode","I"),
        env->GetFieldID(key,"mRepeatCount","I"),env->GetFieldID(key,"mFlags","I"),env->GetFieldID(key,"mDownTime","J"),
        env->GetFieldID(key,"mEventTime","J")};
    env->DeleteLocalRef(key);
    return input_queue_class.finish && input_queue_class.native_ptr && input_queue_class.referent && !env->ExceptionCheck();
}
