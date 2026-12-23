// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libandroid.so's functions beyond assets, loopers, windows and input
// (app_native.cpp, framework_native_activity.cpp): what the original
// frameworks/base native/android answers on a device in this state. Every
// function here is called by the app's System V code. Callbacks a device makes
// from a binder thread come from a thread of the pool here.
#include "app_native.h"
#include "bionic_runtime.hpp"
#include "frame_clock.h"
#include "ndk_symbols.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#define SYSV __attribute__((sysv_abi))

namespace {
// ATrace_*: a device where nobody records a trace. The original (trace.cpp over
// libcutils) asks whether the app's tag is enabled first, and does nothing
// when it is not.
SYSV bool trace_enabled(){return false;}
SYSV void trace_begin(const char*){}
SYSV void trace_end(){}
SYSV void trace_async(const char*,int32_t){}
SYSV void trace_counter(const char*,int64_t){}

constexpr int kEPERM=1,kENOMEM=12,kEINVAL=22,kENOTSUP=95;
// Runs work on a thread of the pool that may call the app's ELF code.
void CALLBACK run_work(PTP_CALLBACK_INSTANCE instance,void* context) {
    std::unique_ptr<std::function<void()>> work(static_cast<std::function<void()>*>(context));
    CallbackMayRunLong(instance);adr_bionic::ensure_thread();(*work)();
}
bool later(std::function<void()> work) {
    auto kept=std::make_unique<std::function<void()>>(std::move(work));
    if(!TrySubmitThreadpoolCallback(run_work,kept.get(),nullptr))return false;
    kept.release();return true;
}

// ----------------------------------------------------------- AChoreographer
// The display's vsync (HostVsync.java): 60 Hz ticks of the clock that System.nanoTime reads. A
// request is answered once, at the next tick, on the Looper of the thread that asked; one thread
// waits for the ticks and wakes the loopers that have a request, through their eventfd.
constexpr int64_t kFrame=16666667;
constexpr int64_t kSysRead=0,kSysWrite=1,kSysEventfd=290;
using FrameCallback64=void (SYSV*)(int64_t,void*);
struct Choreographer;
struct FrameData {int64_t time;uint64_t frame;};
using VsyncCallback=void (SYSV*)(const FrameData*,void*);
using RefreshCallback=void (SYSV*)(int64_t,void*);
struct Choreographer {
    struct Frame {int64_t due;FrameCallback64 callback;VsyncCallback vsync;void* data;};
    struct Refresh {RefreshCallback callback;void* data;bool told;};
    int event=-1;std::mutex lock;std::vector<Frame> frames;std::vector<Refresh> refresh;
};
thread_local Choreographer* t_choreographer=nullptr;
class VsyncThread {
public:
    // Wakes `target` at `tick` (0: now, as soon as the thread runs).
    void request(Choreographer* target,int64_t tick) {
        std::lock_guard<std::mutex> guard(lock_);
        for(auto& r:requests_)if(r.target==target){r.tick=std::min(r.tick,tick);changed_.notify_one();return;}
        requests_.push_back({target,tick});
        if(!started_){started_=true;std::thread([this]{run();}).detach();}
        changed_.notify_one();
    }
private:
    struct Request {Choreographer* target;int64_t tick;};
    void run() {
        HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
        std::unique_lock<std::mutex> guard(lock_);
        for(;;) {
            while(requests_.empty())changed_.wait(guard);
            const int64_t now=androdos_frame::now_ns();int64_t next=INT64_MAX;
            for(size_t i=0;i<requests_.size();) {
                if(requests_[i].tick<=now) {
                    const uint64_t one=1;adr_bionic::host_syscall(kSysWrite,requests_[i].target->event,reinterpret_cast<int64_t>(&one),8);
                    requests_.erase(requests_.begin()+static_cast<ptrdiff_t>(i));
                } else next=std::min(next,requests_[i++].tick);
            }
            if(next==INT64_MAX)continue;
            // Up to a frame at a time: a request may come for an earlier tick.
            const int64_t wait=std::min(next-now,kFrame);guard.unlock();
            LARGE_INTEGER due;due.QuadPart=-(wait+99)/100;
            if(!timer || !SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE) || WaitForSingleObject(timer,1000)!=WAIT_OBJECT_0)Sleep(1);
            guard.lock();
        }
    }
    std::mutex lock_;std::condition_variable changed_;std::vector<Request> requests_;bool started_=false;
};
VsyncThread& vsync_thread(){static auto* thread=new VsyncThread;return *thread;}  // never destroyed: its thread runs until the process ends
int64_t tick_after(int64_t time){return (time/kFrame+1)*kFrame;}
SYSV int choreographer_event(int fd,int,void* context) {
    auto& c=*static_cast<Choreographer*>(context);uint64_t count;adr_bionic::host_syscall(kSysRead,fd,reinterpret_cast<int64_t>(&count),8);
    const int64_t vsync=androdos_frame::now_ns()/kFrame*kFrame;
    std::vector<Choreographer::Frame> due;std::vector<Choreographer::Refresh> tell;int64_t next=INT64_MAX;
    {
        std::lock_guard<std::mutex> guard(c.lock);
        for(auto& r:c.refresh)if(!r.told){r.told=true;tell.push_back(r);}
        auto rest=std::stable_partition(c.frames.begin(),c.frames.end(),[&](const auto& f){return f.due<vsync;});
        due.assign(c.frames.begin(),rest);c.frames.erase(c.frames.begin(),rest);
        std::stable_sort(due.begin(),due.end(),[](const auto& a,const auto& b){return a.due<b.due;});
        for(const auto& f:c.frames)next=std::min(next,f.due);
    }
    if(next!=INT64_MAX)vsync_thread().request(&c,tick_after(next));
    for(const auto& r:tell)r.callback(kFrame,r.data);
    const FrameData data{vsync,static_cast<uint64_t>(vsync/kFrame)};
    for(const auto& f:due) {
        if(f.vsync)f.vsync(&data,f.data);
        else f.callback(vsync,f.data);
    }
    return 1;
}
SYSV Choreographer* choreographer_instance() {
    if(t_choreographer)return t_choreographer;
    void* looper=AndroDosAppLooper();if(!looper)return nullptr;  // as the original: a thread without a Looper has none
    auto c=std::make_unique<Choreographer>();
    c->event=static_cast<int>(adr_bionic::host_syscall(kSysEventfd,0,0x800|0x80000));  // EFD_NONBLOCK|EFD_CLOEXEC
    if(c->event<0 || AndroDosAppLooperAddFd(looper,c->event,-2,1,reinterpret_cast<void*>(&choreographer_event),c.get())!=1)return nullptr;
    return t_choreographer=c.release();  // as long as the thread's Looper, which keeps it
}
void post(Choreographer* c,FrameCallback64 callback,VsyncCallback vsync,void* data,int64_t delay_ms) {
    if(!c || (!callback && !vsync))return;
    const int64_t due=androdos_frame::now_ns()+std::max<int64_t>(delay_ms,0)*1000000;
    {std::lock_guard<std::mutex> guard(c->lock);c->frames.push_back({due,callback,vsync,data});}
    vsync_thread().request(c,tick_after(due));
}
// (The 32-bit time of the first form is a long: 64 bits here.)
SYSV void choreographer_post(Choreographer* c,FrameCallback64 callback,void* data){post(c,callback,nullptr,data,0);}
SYSV void choreographer_post_delayed(Choreographer* c,FrameCallback64 callback,void* data,int64_t delay){post(c,callback,nullptr,data,delay);}
SYSV void choreographer_post_delayed64(Choreographer* c,FrameCallback64 callback,void* data,uint32_t delay){post(c,callback,nullptr,data,delay);}
SYSV void choreographer_post_vsync(Choreographer* c,VsyncCallback callback,void* data){post(c,nullptr,callback,data,0);}
SYSV void choreographer_refresh(Choreographer* c,RefreshCallback callback,void* data) {
    if(!c || !callback)return;
    {std::lock_guard<std::mutex> guard(c->lock);
     for(const auto& r:c->refresh)if(r.callback==callback && r.data==data)return;
     c->refresh.push_back({callback,data,false});}
    vsync_thread().request(c,0);  // the present rate is told once; it does not change
}
SYSV void choreographer_no_refresh(Choreographer* c,RefreshCallback callback,void* data) {
    if(!c)return;
    std::lock_guard<std::mutex> guard(c->lock);
    c->refresh.erase(std::remove_if(c->refresh.begin(),c->refresh.end(),[&](const auto& r){return r.callback==callback && r.data==data;}),c->refresh.end());
}
// One timeline, as HostVsync gives: work due a frame after the tick, shown a frame later.
SYSV int64_t frame_time(const FrameData* f){return f->time;}
SYSV size_t frame_timelines(const FrameData*){return 1;}
SYSV size_t frame_preferred(const FrameData*){return 0;}
SYSV int64_t frame_vsync_id(const FrameData* f,size_t i){return i?-1:static_cast<int64_t>(f->frame);}
SYSV int64_t frame_presentation(const FrameData* f,size_t i){return i?0:f->time+2*kFrame;}
SYSV int64_t frame_deadline(const FrameData* f,size_t i){return i?0:f->time+kFrame;}

// ----------------------------------------------------------------- AThermal
// The thermal service here (HostThermalService.java) reads no sensors: status NONE, told to a
// listener once, and no headroom (NaN).
using ThermalCallback=void (SYSV*)(void*,int);
struct ThermalState {std::mutex lock;struct Listener {ThermalCallback callback;void* data;};std::vector<Listener> listeners;bool registered=false;
    struct Headroom {void* callback;void* data;};std::vector<Headroom> headroom;};
struct ThermalManager {std::shared_ptr<ThermalState> state=std::make_shared<ThermalState>();};
struct ThermalThreshold {float headroom;int status;};
SYSV ThermalManager* thermal_acquire(){return new ThermalManager;}
SYSV void thermal_release(ThermalManager* m) {
    if(!m)return;
    {std::lock_guard<std::mutex> guard(m->state->lock);m->state->listeners.clear();}
    delete m;
}
SYSV int thermal_status(ThermalManager*){return 0;}  // ATHERMAL_STATUS_NONE
SYSV int thermal_register(ThermalManager* m,ThermalCallback callback,void* data) {
    ThermalState& s=*m->state;std::lock_guard<std::mutex> guard(s.lock);
    if(!callback)return kEINVAL;
    for(const auto& l:s.listeners)if(l.callback==callback && l.data==data)return kEINVAL;
    s.listeners.push_back({callback,data});
    if(!s.registered) {
        s.registered=true;auto state=m->state;
        later([state]{std::lock_guard<std::mutex> held(state->lock);for(const auto& l:state->listeners)l.callback(l.data,0);});
    }
    return 0;
}
SYSV int thermal_unregister(ThermalManager* m,ThermalCallback callback,void* data) {
    ThermalState& s=*m->state;std::lock_guard<std::mutex> guard(s.lock);
    const auto it=std::find_if(s.listeners.begin(),s.listeners.end(),[&](const auto& l){return l.callback==callback && l.data==data;});
    if(it==s.listeners.end())return kEINVAL;
    s.listeners.erase(it);if(s.listeners.empty())s.registered=false;
    return 0;
}
SYSV float thermal_headroom(ThermalManager*,int){return std::numeric_limits<float>::quiet_NaN();}
SYSV int thermal_thresholds(ThermalManager*,const ThermalThreshold** out,size_t* size) {
    if(!out || *out || !size)return kEINVAL;
    static const ThermalThreshold none[]={{NAN,0},{NAN,1},{NAN,2},{NAN,3},{NAN,4},{NAN,5},{NAN,6}};
    *out=none;*size=std::size(none);return 0;
}
SYSV int thermal_headroom_register(ThermalManager* m,void* callback,void* data) {
    ThermalState& s=*m->state;std::lock_guard<std::mutex> guard(s.lock);
    if(!callback)return kEINVAL;
    for(const auto& l:s.headroom)if(l.callback==callback && l.data==data)return kEINVAL;
    s.headroom.push_back({callback,data});return 0;
}
SYSV int thermal_headroom_unregister(ThermalManager* m,void* callback,void* data) {
    ThermalState& s=*m->state;std::lock_guard<std::mutex> guard(s.lock);
    const auto it=std::find_if(s.headroom.begin(),s.headroom.end(),[&](const auto& l){return l.callback==callback && l.data==data;});
    if(it==s.headroom.end())return kEINVAL;
    s.headroom.erase(it);return 0;
}

// -------------------------------------------- APerformanceHint, ASystemHealth
// A device without performance hint support: there is no manager, so no session; the objects an
// app may fill for one exist, and nothing reads them.
struct HintValues {int64_t values[4];};
SYSV void* hint_manager(){return nullptr;}
SYSV void* hint_no_session(void*,const int32_t*,size_t,int64_t){return nullptr;}
SYSV int hint_no_session_config(void*,void*,void** session){if(session)*session=nullptr;return kENOTSUP;}
SYSV int64_t hint_rate(void*){return -1;}
SYSV int hint_threads(void*){return 0;}
SYSV bool hint_feature(int){return false;}
SYSV int hint_no_target(void*){return kEINVAL;}
SYSV void hint_close(void*){}
SYSV void* hint_object(){return new HintValues{};}
SYSV void hint_release(void* object){delete static_cast<HintValues*>(object);}
SYSV void hint_set(void*){}
SYSV int health_unsupported(void*,void*){return kENOTSUP;}

// ----------------------------------------------------- APermissionManager
SYSV int permission_check(const char* permission,int32_t pid,uint32_t uid,int32_t* result) {
    constexpr int kOk=0,kError=1,kUnavailable=2;
    if(!permission || !result)return kError;
    JavaVM* vm=nullptr;jsize count=0;if(JNI_GetCreatedJavaVMs(&vm,1,&count)!=JNI_OK || !count)return kUnavailable;
    JNIEnv* env=nullptr;const bool attached=vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK;
    if(!attached && vm->AttachCurrentThread(&env,nullptr)!=JNI_OK)return kUnavailable;
    int status=kUnavailable;
    if(!env->ExceptionCheck() && env->PushLocalFrame(8)==0) {
        jclass thread=env->FindClass("android/app/ActivityThread");
        const jmethodID current=thread?env->GetStaticMethodID(thread,"currentApplication","()Landroid/app/Application;"):nullptr;
        jobject app=current?env->CallStaticObjectMethod(thread,current):nullptr;
        jclass context=app?env->FindClass("android/content/Context"):nullptr;
        const jmethodID check=context?env->GetMethodID(context,"checkPermission","(Ljava/lang/String;II)I"):nullptr;
        jstring name=check?env->NewStringUTF(permission):nullptr;
        if(name){const jint answer=env->CallIntMethod(app,check,name,static_cast<jint>(pid),static_cast<jint>(uid));if(!env->ExceptionCheck()){*result=answer;status=kOk;}else status=kError;}
        env->ExceptionClear();env->PopLocalFrame(nullptr);
    }
    if(!attached)vm->DetachCurrentThread();
    return status;
}

// ------------------------------------------------------------ ASharedMemory
// Results are an error with -1, as bionic's calls give them, but for a size of 0 (BAD_VALUE).
int memory_result(int64_t value){if(value>=0)return static_cast<int>(value);AndroDosAppSetErrno(static_cast<int>(-value));return -1;}
SYSV int memory_create(const char*,size_t size){return size?memory_result(adr_bionic::memory_create(size)):-kEINVAL;}
SYSV size_t memory_get_size(int fd){const int64_t size=adr_bionic::memory_size(fd);return size>0?static_cast<size_t>(size):0;}
SYSV int memory_set_prot(int fd,int prot){return memory_result(adr_bionic::memory_protect(fd,prot));}
SYSV int memory_from_java(JNIEnv* app,jobject memory) {
    if(!app || !memory)return -1;
    JNIEnv* env=AndroDosAppRealEnv(app);
    jclass type=env->FindClass("android/os/SharedMemory");
    if(!type || !env->IsInstanceOf(memory,type)){env->ExceptionClear();return -1;}
    const jmethodID method=env->GetMethodID(type,"getFd","()I");env->DeleteLocalRef(type);
    const jint number=method?env->CallIntMethod(memory,method):-1;if(env->ExceptionCheck() || number<0)return -1;
    // Java's descriptors are libcore's (owned_files.cpp): the native one is over the same file.
    HMODULE javacore=GetModuleHandleW(L"libjavacore.so");
    const auto file=javacore?reinterpret_cast<HANDLE (*)(jint)>(reinterpret_cast<void*>(GetProcAddress(javacore,"AndroDosGuestFileHandle"))):nullptr;
    const auto writable=javacore?reinterpret_cast<bool (*)(jint)>(reinterpret_cast<void*>(GetProcAddress(javacore,"AndroDosGuestFileWritable"))):nullptr;
    HANDLE handle=file?file(number):nullptr;if(!handle)return memory_result(-9);
    return memory_result(adr_bionic::memory_adopt(handle,writable && writable(number)?7:5));
}

// --------------------------------------------------- AObbInfo, AStorageManager
// An OBB file's footer, as androidfw's ObbFile reads it. Mounting one needs vold's loop devices: the
// storage service answers that it could not, and no OBB is mounted.
struct ObbInfo {std::string package;int32_t version=0,flags=0;};
uint32_t le32(const uint8_t* p){return p[0]|static_cast<uint32_t>(p[1])<<8|static_cast<uint32_t>(p[2])<<16|static_cast<uint32_t>(p[3])<<24;}
bool read_exactly(int64_t fd,uint8_t* out,size_t size) {
    for(size_t done=0;done<size;){const int64_t n=adr_bionic::host_syscall(kSysRead,fd,reinterpret_cast<int64_t>(out+done),static_cast<int64_t>(size-done));if(n<=0)return false;done+=static_cast<size_t>(n);}
    return true;
}
SYSV ObbInfo* obb_scan(const char* name) {
    constexpr uint32_t kSignature=0x01059983,kTag=8,kMin=33,kMaxFooter=32768,kPackageAt=24;
    if(!name)return nullptr;
    const int64_t fd=adr_bionic::host_syscall(257,-100,reinterpret_cast<int64_t>(name),0x80000);if(fd<0)return nullptr;  // openat, O_CLOEXEC
    struct Close {int64_t fd;~Close(){adr_bionic::host_syscall(3,fd);}} close{fd};
    const int64_t length=adr_bionic::host_syscall(8,fd,0,2);  // lseek, SEEK_END
    uint8_t tag[kTag];
    if(length<static_cast<int64_t>(kMin) || adr_bionic::host_syscall(8,fd,length-kTag,0)<0 || !read_exactly(fd,tag,kTag) || le32(tag+4)!=kSignature)return nullptr;
    const uint32_t size=le32(tag);if(size>length-kTag || size>kMaxFooter || size<kMin-kTag)return nullptr;
    std::vector<uint8_t> footer(size);
    if(adr_bionic::host_syscall(8,fd,length-kTag-size,0)<0 || !read_exactly(fd,footer.data(),size) || le32(footer.data())!=1)return nullptr;
    const uint32_t text=le32(footer.data()+20);if(!text || text>size-kPackageAt)return nullptr;
    auto info=std::make_unique<ObbInfo>();info->version=static_cast<int32_t>(le32(footer.data()+4));info->flags=static_cast<int32_t>(le32(footer.data()+8));
    info->package.assign(reinterpret_cast<const char*>(footer.data()+kPackageAt),text);return info.release();
}
SYSV void obb_delete(ObbInfo* info){delete info;}
SYSV const char* obb_package(ObbInfo* info){return info->package.c_str();}
SYSV int32_t obb_version(ObbInfo* info){return info->version;}
SYSV int32_t obb_flags(ObbInfo* info){return info->flags;}
using ObbCallback=void (SYSV*)(const char*,int32_t,void*);
struct StorageManager {};
SYSV StorageManager* storage_new(){return new StorageManager;}
SYSV void storage_delete(StorageManager* manager){delete manager;}
void obb_answer(const char* name,int32_t state,ObbCallback callback,void* data) {
    if(callback)later([name=std::string(name),state,callback,data]{callback(name.c_str(),state,data);});
}
SYSV void storage_mount(StorageManager*,const char* name,const char* key,ObbCallback callback,void* data) {
    if(key && *key)return;  // encrypted OBBs are no longer supported: no answer, as the original
    const std::unique_ptr<ObbInfo> info(obb_scan(name));if(!info)return;  // the same
    obb_answer(name,21,callback,data);  // AOBB_STATE_ERROR_COULD_NOT_MOUNT
}
SYSV void storage_unmount(StorageManager*,const char* name,int,ObbCallback callback,void* data){if(name)obb_answer(name,23,callback,data);}  // _ERROR_NOT_MOUNTED
SYSV int storage_mounted(StorageManager*,const char*){return 0;}
SYSV const char* storage_path(StorageManager*,const char*){return nullptr;}

const AdrNdkEntry kEntries[]={
    ADR_NDK_ENTRY("ATrace_isEnabled",trace_enabled),ADR_NDK_ENTRY("ATrace_beginSection",trace_begin),ADR_NDK_ENTRY("ATrace_endSection",trace_end),
    ADR_NDK_ENTRY("ATrace_beginAsyncSection",trace_async),ADR_NDK_ENTRY("ATrace_endAsyncSection",trace_async),ADR_NDK_ENTRY("ATrace_setCounter",trace_counter),
    ADR_NDK_ENTRY("AChoreographer_getInstance",choreographer_instance),ADR_NDK_ENTRY("AChoreographer_postFrameCallback",choreographer_post),
    ADR_NDK_ENTRY("AChoreographer_postFrameCallbackDelayed",choreographer_post_delayed),ADR_NDK_ENTRY("AChoreographer_postFrameCallback64",choreographer_post),
    ADR_NDK_ENTRY("AChoreographer_postFrameCallbackDelayed64",choreographer_post_delayed64),ADR_NDK_ENTRY("AChoreographer_postVsyncCallback",choreographer_post_vsync),
    ADR_NDK_ENTRY("AChoreographer_registerRefreshRateCallback",choreographer_refresh),ADR_NDK_ENTRY("AChoreographer_unregisterRefreshRateCallback",choreographer_no_refresh),
    ADR_NDK_ENTRY("AChoreographerFrameCallbackData_getFrameTimeNanos",frame_time),
    ADR_NDK_ENTRY("AChoreographerFrameCallbackData_getFrameTimelinesLength",frame_timelines),
    ADR_NDK_ENTRY("AChoreographerFrameCallbackData_getPreferredFrameTimelineIndex",frame_preferred),
    ADR_NDK_ENTRY("AChoreographerFrameCallbackData_getFrameTimelineVsyncId",frame_vsync_id),
    ADR_NDK_ENTRY("AChoreographerFrameCallbackData_getFrameTimelineExpectedPresentationTimeNanos",frame_presentation),
    ADR_NDK_ENTRY("AChoreographerFrameCallbackData_getFrameTimelineDeadlineNanos",frame_deadline),
    ADR_NDK_ENTRY("AThermal_acquireManager",thermal_acquire),ADR_NDK_ENTRY("AThermal_releaseManager",thermal_release),
    ADR_NDK_ENTRY("AThermal_getCurrentThermalStatus",thermal_status),ADR_NDK_ENTRY("AThermal_registerThermalStatusListener",thermal_register),
    ADR_NDK_ENTRY("AThermal_unregisterThermalStatusListener",thermal_unregister),ADR_NDK_ENTRY("AThermal_getThermalHeadroom",thermal_headroom),
    ADR_NDK_ENTRY("AThermal_getThermalHeadroomThresholds",thermal_thresholds),
    ADR_NDK_ENTRY("AThermal_registerThermalHeadroomListener",thermal_headroom_register),
    ADR_NDK_ENTRY("AThermal_unregisterThermalHeadroomListener",thermal_headroom_unregister),
    ADR_NDK_ENTRY("APerformanceHint_getManager",hint_manager),ADR_NDK_ENTRY("APerformanceHint_createSession",hint_no_session),
    ADR_NDK_ENTRY("APerformanceHint_createSessionUsingConfig",hint_no_session_config),
    ADR_NDK_ENTRY("APerformanceHint_getPreferredUpdateRateNanos",hint_rate),ADR_NDK_ENTRY("APerformanceHint_getMaxGraphicsPipelineThreadsCount",hint_threads),
    ADR_NDK_ENTRY("APerformanceHint_isFeatureSupported",hint_feature),ADR_NDK_ENTRY("APerformanceHint_updateTargetWorkDuration",hint_no_target),
    ADR_NDK_ENTRY("APerformanceHint_reportActualWorkDuration",hint_no_target),ADR_NDK_ENTRY("APerformanceHint_reportActualWorkDuration2",hint_no_target),
    ADR_NDK_ENTRY("APerformanceHint_closeSession",hint_close),ADR_NDK_ENTRY("APerformanceHint_setThreads",hint_no_target),
    ADR_NDK_ENTRY("APerformanceHint_setPreferPowerEfficiency",hint_no_target),ADR_NDK_ENTRY("APerformanceHint_borrowSessionFromJava",hint_no_session),
    ADR_NDK_ENTRY("APerformanceHint_setNativeSurfaces",hint_no_target),ADR_NDK_ENTRY("APerformanceHint_notifyWorkloadIncrease",hint_no_target),
    ADR_NDK_ENTRY("APerformanceHint_notifyWorkloadSpike",hint_no_target),ADR_NDK_ENTRY("APerformanceHint_notifyWorkloadReset",hint_no_target),
    ADR_NDK_ENTRY("AWorkDuration_create",hint_object),ADR_NDK_ENTRY("AWorkDuration_release",hint_release),
    ADR_NDK_ENTRY("AWorkDuration_setActualTotalDurationNanos",hint_set),ADR_NDK_ENTRY("AWorkDuration_setWorkPeriodStartTimestampNanos",hint_set),
    ADR_NDK_ENTRY("AWorkDuration_setActualCpuDurationNanos",hint_set),ADR_NDK_ENTRY("AWorkDuration_setActualGpuDurationNanos",hint_set),
    ADR_NDK_ENTRY("ASessionCreationConfig_create",hint_object),ADR_NDK_ENTRY("ASessionCreationConfig_release",hint_release),
    ADR_NDK_ENTRY("ASessionCreationConfig_setTids",hint_set),ADR_NDK_ENTRY("ASessionCreationConfig_setTargetWorkDurationNanos",hint_set),
    ADR_NDK_ENTRY("ASessionCreationConfig_setPreferPowerEfficiency",hint_set),ADR_NDK_ENTRY("ASessionCreationConfig_setGraphicsPipeline",hint_set),
    ADR_NDK_ENTRY("ASessionCreationConfig_setNativeSurfaces",hint_set),ADR_NDK_ENTRY("ASessionCreationConfig_setUseAutoTiming",hint_set),
    ADR_NDK_ENTRY("ASystemHealth_getCpuHeadroom",health_unsupported),ADR_NDK_ENTRY("ASystemHealth_getGpuHeadroom",health_unsupported),
    ADR_NDK_ENTRY("ASystemHealth_getCpuHeadroomMinIntervalMillis",health_unsupported),ADR_NDK_ENTRY("ASystemHealth_getGpuHeadroomMinIntervalMillis",health_unsupported),
    ADR_NDK_ENTRY("ASystemHealth_getCpuHeadroomCalculationWindowRange",health_unsupported),
    ADR_NDK_ENTRY("ASystemHealth_getGpuHeadroomCalculationWindowRange",health_unsupported),ADR_NDK_ENTRY("ASystemHealth_getMaxCpuHeadroomTidsSize",health_unsupported),
    ADR_NDK_ENTRY("APermissionManager_checkPermission",permission_check),
    ADR_NDK_ENTRY("ASharedMemory_create",memory_create),ADR_NDK_ENTRY("ASharedMemory_getSize",memory_get_size),
    ADR_NDK_ENTRY("ASharedMemory_setProt",memory_set_prot),ADR_NDK_ENTRY("ASharedMemory_dupFromJava",memory_from_java),
    ADR_NDK_ENTRY("AObbScanner_getObbInfo",obb_scan),ADR_NDK_ENTRY("AObbInfo_delete",obb_delete),ADR_NDK_ENTRY("AObbInfo_getPackageName",obb_package),
    ADR_NDK_ENTRY("AObbInfo_getVersion",obb_version),ADR_NDK_ENTRY("AObbInfo_getFlags",obb_flags),
    ADR_NDK_ENTRY("AStorageManager_new",storage_new),ADR_NDK_ENTRY("AStorageManager_delete",storage_delete),
    ADR_NDK_ENTRY("AStorageManager_mountObb",storage_mount),ADR_NDK_ENTRY("AStorageManager_unmountObb",storage_unmount),
    ADR_NDK_ENTRY("AStorageManager_isObbMounted",storage_mounted),ADR_NDK_ENTRY("AStorageManager_getMountedObbPath",storage_path),
};
}

void* AndroDosNdkSymbol(const char* name) noexcept {
    if(!name)return nullptr;
    if(void* address=AdrNdkFind(kEntries,name))return address;
    if(void* address=AndroDosNdkNetSymbol(name))return address;
    if(void* address=AndroDosNdkBufferSymbol(name))return address;
    if(void* address=AndroDosNdkSurfaceControlSymbol(name))return address;
    using Symbol=void* (*)(const char*);  // art/framework/windows/ndk_graphics.cpp
    static const Symbol graphics=[]()->Symbol {
        HMODULE resources=GetModuleHandleW(L"AndroDosFrameworkResources.dll");
        return resources?reinterpret_cast<Symbol>(reinterpret_cast<void*>(GetProcAddress(resources,"AndroDosNdkGraphicsSymbol"))):nullptr;
    }();
    return graphics?graphics(name):nullptr;
}
// For the resource module's side of functions that take a descriptor of the app's native code.
extern "C" __declspec(dllexport) int64_t AndroDosArtVmAppSystemCall(int64_t number,int64_t a,int64_t b,int64_t c,int64_t d) {
    return adr_bionic::host_syscall(number,a,b,c,d);
}
extern "C" __declspec(dllexport) void* AndroDosArtVmNdkSymbol(const char* name){return AndroDosNdkSymbol(name);}
extern "C" __declspec(dllexport) HANDLE AndroDosArtVmAppFile(int fd){return adr_bionic::file_handle(fd);}

// libmediandk.so is in the resource module (art/framework/windows/ndk_image_reader.cpp and
// mediacodec/jni/ndk_media.cpp); without that module it loads with no function.
namespace {
struct SystemLibrary {const char* name;void* (*symbol)(const char*) noexcept;};
void* media_symbol(const char* name) noexcept {
    using Symbol=void* (*)(const char*);  // art/framework/windows/ndk_image_reader.cpp
    static const Symbol symbol=[]()->Symbol {
        HMODULE resources=GetModuleHandleW(L"AndroDosFrameworkResources.dll");
        return resources?reinterpret_cast<Symbol>(reinterpret_cast<void*>(GetProcAddress(resources,"AndroDosNdkMediaLibrarySymbol"))):nullptr;
    }();
    return symbol?symbol(name):nullptr;
}
const SystemLibrary kLibraries[]={
    {"libmediandk.so",&media_symbol},{"libsync.so",&AndroDosNdkSyncSymbol},{"libnativehelper.so",&AndroDosNdkHelperSymbol},
};
}
const void* AndroDosNdkLibrary(const char* name) noexcept {
    for(const auto& library:kLibraries)if(std::strcmp(library.name,name)==0)return &library;
    return nullptr;
}
bool AndroDosNdkIsLibrary(const void* handle) noexcept {
    for(const auto& library:kLibraries)if(handle==&library)return true;
    return false;
}
void* AndroDosNdkLibrarySymbol(const void* handle,const char* name) noexcept {
    return name?static_cast<const SystemLibrary*>(handle)->symbol(name):nullptr;
}
