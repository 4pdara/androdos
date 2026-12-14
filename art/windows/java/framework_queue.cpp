// Framework MessageQueue waits on owned Windows events. Message scheduling stays
// in the original Java MessageQueue; Java's file-descriptor listeners
// (nativeSetFileDescriptorEvents) are not implemented and must never silently
// report success. Engine components add event sources to a queue (as native
// code adds file descriptors to a Looper): pollOnce wakes when one is signaled
// and runs its callback on the queue's thread, as Looper::pollOnce runs fd
// callbacks. libandroid's ALooper of the queue's thread is one such source
// (app_native.cpp): the app's descriptors are polled there.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace {
struct Source{HANDLE event;void (*callback)(JNIEnv*,void*);void* context;uint64_t id;};
struct Queue {
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    DWORD owner=GetCurrentThreadId();
    std::atomic<bool> polling{false},closed{false};
    std::mutex sources_lock;std::vector<Source> sources;uint64_t next_source=1;
    ~Queue(){if(event)CloseHandle(event);}
};
constexpr size_t kMaxSources=MAXIMUM_WAIT_OBJECTS-1;
// Runs the callback of every signaled source still registered (a callback may
// remove another source on this thread).
void run_sources(JNIEnv* env,Queue& queue,const std::vector<Source>& snapshot,HANDLE first) {
    for(const auto& source:snapshot) {
        if(env->ExceptionCheck())return;
        if(source.event!=first && WaitForSingleObject(source.event,0)!=WAIT_OBJECT_0)continue;
        bool registered=false;
        {std::lock_guard<std::mutex> hold(queue.sources_lock);
         for(const auto& s:queue.sources)if(s.id==source.id){registered=true;break;}}
        if(registered)source.callback(env,source.context);
    }
}
std::mutex queues_lock;
std::unordered_map<jlong,std::shared_ptr<Queue>> queues;
jlong next_queue=1;
void fail(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);
    if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
std::shared_ptr<Queue> find(JNIEnv* env,jlong id) {
    std::shared_ptr<Queue> result;
    {std::lock_guard<std::mutex> lock(queues_lock);auto it=queues.find(id);if(it!=queues.end())result=it->second;}
    if(!result)fail(env,"java/lang/IllegalStateException","Unknown or disposed MessageQueue");
    return result;
}
jlong queue_init(JNIEnv* env,jclass) {
    // Hold the bound check and insertion in one critical section.
    std::lock_guard<std::mutex> lock(queues_lock);
    if(queues.size()>=64 || next_queue==std::numeric_limits<jlong>::max()) {
        fail(env,"java/lang/IllegalStateException","Windows MessageQueue limit reached");return 0;
    }
    try {
        auto queue=std::make_shared<Queue>();
        if(!queue->event){fail(env,"java/lang/IllegalStateException","Cannot allocate Windows MessageQueue event");return 0;}
        const auto id=next_queue++;queues.emplace(id,std::move(queue));return id;
    } catch(const std::bad_alloc&) {
        fail(env,"java/lang/OutOfMemoryError","Cannot allocate Windows MessageQueue");return 0;
    }
}
void queue_destroy(JNIEnv* env,jclass,jlong id) {
    std::shared_ptr<Queue> queue;
    {std::lock_guard<std::mutex> lock(queues_lock);auto it=queues.find(id);
     if(it!=queues.end()){queue=it->second;queues.erase(it);}}
    if(!queue){fail(env,"java/lang/IllegalStateException","Unknown or disposed MessageQueue");return;}
    // A concurrent wait owns a shared reference, so no HANDLE can be closed
    // beneath WaitForSingleObject. Disposing also releases that waiter.
    queue->closed.store(true);SetEvent(queue->event);
}
void queue_poll(JNIEnv* env,jobject,jlong id,jint timeout) {
    auto queue=find(env,id);if(!queue)return;
    if(timeout< -1 || queue->owner!=GetCurrentThreadId()) {
        fail(env,"java/lang/IllegalArgumentException","Invalid MessageQueue polling thread or timeout");return;
    }
    if(queue->closed.load())return;
    std::vector<Source> snapshot;
    {std::lock_guard<std::mutex> hold(queue->sources_lock);snapshot=queue->sources;}
    HANDLE handles[MAXIMUM_WAIT_OBJECTS];handles[0]=queue->event;
    for(size_t i=0;i<snapshot.size();++i)handles[i+1]=snapshot[i].event;
    queue->polling.store(true);
    const auto result=WaitForMultipleObjects(static_cast<DWORD>(snapshot.size()+1),handles,FALSE,timeout<0 ? INFINITE : static_cast<DWORD>(timeout));
    queue->polling.store(false);
    if(result==WAIT_TIMEOUT)return;
    if(result<WAIT_OBJECT_0 || result>=WAIT_OBJECT_0+snapshot.size()+1) {
        fail(env,"java/lang/IllegalStateException","Windows MessageQueue wait failed");return;
    }
    // A wake (index 0) or a source: run the signaled sources either way, so a
    // busy queue cannot starve them.
    run_sources(env,*queue,snapshot,result==WAIT_OBJECT_0?nullptr:snapshot[result-WAIT_OBJECT_0-1].event);
}
void queue_wake(JNIEnv* env,jclass,jlong id) {
    auto queue=find(env,id);if(!queue)return;
    if(!SetEvent(queue->event))fail(env,"java/lang/IllegalStateException","Windows MessageQueue wake failed");
}
jboolean queue_polling(JNIEnv* env,jclass,jlong id) {
    auto queue=find(env,id);return queue && queue->polling.load() && !queue->closed.load() ? JNI_TRUE : JNI_FALSE;
}
void queue_fd_events(JNIEnv* env,jclass,jlong id,jint,jint) {
    if(!find(env,id))return;
    fail(env,"java/lang/UnsupportedOperationException","Android descriptor event polling is not implemented on Windows");
}
JNINativeMethod methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeInit","()J",queue_init),
    MAKE_JNI_NATIVE_METHOD("nativeDestroy","(J)V",queue_destroy),
    MAKE_JNI_NATIVE_METHOD("nativePollOnce","(JI)V",queue_poll),
    MAKE_JNI_NATIVE_METHOD("nativeWake","(J)V",queue_wake),
    MAKE_JNI_NATIVE_METHOD("nativeIsPolling","(J)Z",queue_polling),
    MAKE_JNI_NATIVE_METHOD("nativeSetFileDescriptorEvents","(JII)V",queue_fd_events)
};
}
// Adds an event source to the queue with this id (the Java MessageQueue's
// mPtr); the callback runs on the queue's thread inside pollOnce. Returns a
// source id (0 when the queue is unknown or full).
uint64_t AndroDosQueueAddSource(jlong id,HANDLE event,void (*callback)(JNIEnv*,void*),void* context) {
    std::shared_ptr<Queue> queue;
    {std::lock_guard<std::mutex> lock(queues_lock);auto it=queues.find(id);if(it!=queues.end())queue=it->second;}
    if(!queue || !event || !callback)return 0;
    std::lock_guard<std::mutex> hold(queue->sources_lock);
    if(queue->sources.size()>=kMaxSources)return 0;
    const uint64_t source=queue->next_source++;
    queue->sources.push_back(Source{event,callback,context,source});
    SetEvent(queue->event);  // a running wait picks the new source up
    return source;
}
// The MessageQueue whose thread is the calling thread (Looper.prepare made it
// there), or 0: libandroid's ALooper binds that thread's native Looper to it
// (app_native.cpp), as Android's MessageQueue owns the thread's Looper.
jlong AndroDosQueueForCurrentThread() {
    const DWORD self=GetCurrentThreadId();
    std::lock_guard<std::mutex> lock(queues_lock);
    for(const auto& row:queues)if(row.second->owner==self && !row.second->closed.load())return row.first;
    return 0;
}
void AndroDosQueueRemoveSource(jlong id,uint64_t source) {
    std::shared_ptr<Queue> queue;
    {std::lock_guard<std::mutex> lock(queues_lock);auto it=queues.find(id);if(it!=queues.end())queue=it->second;}
    if(!queue)return;
    std::lock_guard<std::mutex> hold(queue->sources_lock);
    for(auto it=queue->sources.begin();it!=queue->sources.end();++it)if(it->id==source){queue->sources.erase(it);break;}
}

bool AndroDosRegisterFrameworkQueue(JNIEnv* env) {
    auto type=env->FindClass("android/os/MessageQueue");if(!type)return false;
    const auto result=env->RegisterNatives(type,methods,sizeof(methods)/sizeof(methods[0]));
    env->DeleteLocalRef(type);return result==JNI_OK && !env->ExceptionCheck();
}
bool AndroDosCheckFrameworkQueue(JNIEnv* env) {
    auto looper_type=env->FindClass("android/os/Looper");if(!looper_type)return false;
    auto get_main=env->GetStaticMethodID(looper_type,"getMainLooper","()Landroid/os/Looper;");if(!get_main)return false;
    auto main=env->CallStaticObjectMethodA(looper_type,get_main,nullptr);if(!main || env->ExceptionCheck())return false;
    auto field=env->GetFieldID(looper_type,"mQueue","Landroid/os/MessageQueue;");if(!field)return false;
    auto object=env->GetObjectField(main,field);if(!object || env->ExceptionCheck())return false;
    auto type=env->FindClass("android/os/MessageQueue");if(!type)return false;
    auto pointer=env->GetFieldID(type,"mPtr","J");if(!pointer)return false;
    const auto id=env->GetLongField(object,pointer);if(id<=0 || env->ExceptionCheck())return false;
    auto poll=env->GetMethodID(type,"nativePollOnce","(JI)V");if(!poll)return false;
    auto wake=env->GetStaticMethodID(type,"nativeWake","(J)V");if(!wake)return false;
    jvalue args[2]{};args[0].j=id;args[1].i=20;
    const auto before=GetTickCount64();env->CallVoidMethodA(object,poll,args);
    if(env->ExceptionCheck() || GetTickCount64()-before<10)return false;
    // Wake before polling: the event must retain the wake and avoid a full wait.
    env->CallStaticVoidMethodA(type,wake,args);if(env->ExceptionCheck())return false;
    args[1].i=5000;const auto wake_start=GetTickCount64();env->CallVoidMethodA(object,poll,args);
    if(env->ExceptionCheck() || GetTickCount64()-wake_start>=2500)return false;
    auto expect=[&](const char* name) {
        if(!env->ExceptionCheck())return false;
        auto error=env->ExceptionOccurred();env->ExceptionClear();auto klass=env->FindClass(name);
        const bool correct=klass && env->IsInstanceOf(error,klass);
        if(klass)env->DeleteLocalRef(klass);env->DeleteLocalRef(error);return correct && !env->ExceptionCheck();
    };
    args[0].j=std::numeric_limits<jlong>::max();env->CallStaticVoidMethodA(type,wake,args);
    if(!expect("java/lang/IllegalStateException"))return false;
    auto fd_events=env->GetStaticMethodID(type,"nativeSetFileDescriptorEvents","(JII)V");if(!fd_events)return false;
    jvalue fd_args[3]{};fd_args[0].j=id;fd_args[1].i=999;fd_args[2].i=1;
    env->CallStaticVoidMethodA(type,fd_events,fd_args);
    if(!expect("java/lang/UnsupportedOperationException"))return false;
    env->DeleteLocalRef(type);env->DeleteLocalRef(object);env->DeleteLocalRef(main);env->DeleteLocalRef(looper_type);
    return true;
}
void AndroDosShutdownFrameworkQueues() {
    std::unordered_map<jlong,std::shared_ptr<Queue>> pending;
    {std::lock_guard<std::mutex> lock(queues_lock);pending.swap(queues);}
    for(auto& row:pending){row.second->closed.store(true);SetEvent(row.second->event);}
}
