// Framework MessageQueue waits on owned Windows events. Message scheduling stays
// in the original Java MessageQueue; Android file-descriptor polling is not yet
// implemented and must never silently report success.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace {
struct Queue {
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    DWORD owner=GetCurrentThreadId();
    std::atomic<bool> polling{false},closed{false};
    ~Queue(){if(event)CloseHandle(event);}
};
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
    auto queue=std::make_shared<Queue>();
    if(!queue->event){fail(env,"java/lang/IllegalStateException","Cannot allocate Windows MessageQueue event");return 0;}
    const auto id=next_queue++;queues.emplace(id,std::move(queue));return id;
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
    queue->polling.store(true);
    const auto result=WaitForSingleObject(queue->event,timeout<0 ? INFINITE : static_cast<DWORD>(timeout));
    queue->polling.store(false);
    if(result!=WAIT_OBJECT_0 && result!=WAIT_TIMEOUT)
        fail(env,"java/lang/IllegalStateException","Windows MessageQueue wait failed");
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
bool AndroDosRegisterFrameworkQueue(JNIEnv* env) {
    auto type=env->FindClass("android/os/MessageQueue");if(!type)return false;
    const auto result=env->RegisterNatives(type,methods,sizeof(methods)/sizeof(methods[0]));
    env->DeleteLocalRef(type);return result==JNI_OK && !env->ExceptionCheck();
}
void AndroDosShutdownFrameworkQueues() {
    std::unordered_map<jlong,std::shared_ptr<Queue>> pending;
    {std::lock_guard<std::mutex> lock(queues_lock);pending.swap(queues);}
    for(auto& row:pending){row.second->closed.store(true);SetEvent(row.second->event);}
}
