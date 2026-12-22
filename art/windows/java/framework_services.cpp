// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Log JNI adapter derived from AOSP android_util_Log.cpp:
// Copyright 2006 The Android Open Source Project
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy at https://www.apache.org/licenses/LICENSE-2.0
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Initial hosted Framework services. These back real Framework native methods;
// no Activity/View replacement, Google identity or Android system server.
#include "guest_proc.h"
#include <windows.h>
#include <time.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <log/log.h>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <unordered_map>
#include "system_properties.hpp"

namespace {
void fail(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);
    if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
// The table is shared with native code's property area (system_properties.hpp).
using Property=androdos::SystemProperty;
constexpr const Property* properties=androdos::kSystemProperties;
constexpr size_t property_count=androdos::kSystemPropertyCount;
const Property* by_handle(jlong handle) {
    // Opaque bounded indices, never a guest-provided native pointer.
    return handle>0 && static_cast<uint64_t>(handle)<=property_count ? &properties[handle-1] : nullptr;
}
const Property* by_name(JNIEnv* env,jstring name) {
    if(!name){fail(env,"java/lang/NullPointerException","property name");return nullptr;}
    if(env->GetStringLength(name)>1024){fail(env,"java/lang/IllegalArgumentException","property name too long");return nullptr;}
    const char* text=env->GetStringUTFChars(name,nullptr);if(!text)return nullptr;
    const Property* found=nullptr;
    for(const auto& property:androdos::kSystemProperties)if(std::strcmp(text,property.name)==0){found=&property;break;}
    env->ReleaseStringUTFChars(name,text);return found;
}
template<class T>T integer(const Property* property,T fallback) {
    if(!property || !*property->value)return fallback;
    const char* start=property->value;const char* end=start+std::strlen(start);
    T value{};const auto result=std::from_chars(start,end,value);
    return result.ec==std::errc{} && result.ptr==end ? value : fallback;
}
jboolean boolean(const Property* property,jboolean fallback) {
    if(!property)return fallback;
    const char* value=property->value;
    for(const char* yes:{"1","y","yes","on","true"})if(std::strcmp(value,yes)==0)return JNI_TRUE;
    for(const char* no:{"0","n","no","off","false"})if(std::strcmp(value,no)==0)return JNI_FALSE;
    return fallback;
}
jstring property_get(JNIEnv* env,jclass,jstring key,jstring fallback) {
    const auto* property=by_name(env,key);if(env->ExceptionCheck())return nullptr;
    if(property && *property->value)return env->NewStringUTF(property->value);
    return fallback ? static_cast<jstring>(env->NewLocalRef(fallback)) : env->NewStringUTF("");
}
jint property_int(JNIEnv* env,jclass,jstring key,jint fallback){return integer(by_name(env,key),fallback);}
jlong property_long(JNIEnv* env,jclass,jstring key,jlong fallback){return integer(by_name(env,key),fallback);}
jboolean property_boolean(JNIEnv* env,jclass,jstring key,jboolean fallback){return boolean(by_name(env,key),fallback);}
jlong property_find(JNIEnv* env,jclass,jstring key){const auto* property=by_name(env,key);return property ? property-properties+1 : 0;}
jstring property_handle_get(JNIEnv* env,jclass,jlong handle) {
    const auto* property=by_handle(handle);
    if(!property){fail(env,"java/lang/IllegalArgumentException","invalid property handle");return nullptr;}
    return env->NewStringUTF(property->value);
}
jint property_handle_int(jlong handle,jint fallback){return integer(by_handle(handle),fallback);}
jlong property_handle_long(jlong handle,jlong fallback){return integer(by_handle(handle),fallback);}
jboolean property_handle_boolean(jlong handle,jboolean fallback){return boolean(by_handle(handle),fallback);}
void property_set(JNIEnv* env,jclass,jstring,jstring) {
    fail(env,"java/lang/SecurityException","AndroDos Framework properties are read-only");
}
void property_add_callback(JNIEnv*,jclass) {
    // The Java class keeps the callback list. This immutable service has no
    // external mutation source; explicit report calls below dispatch that list.
}
void property_report(JNIEnv* env,jclass type) {
    auto method=env->GetStaticMethodID(type,"callChangeCallbacks","()V");
    if(method)env->CallStaticVoidMethodA(type,method,nullptr);
}
using PreciseClock=VOID (WINAPI*)(PULONGLONG);
PreciseClock unbiased_clock=nullptr,elapsed_clock=nullptr;
bool initialize_clocks() {
    // These documented Windows 10+ APIs live in KernelBase. Some MinGW
    // Kernel32 import libraries declare them without supplying import symbols.
    // Resolve the already loaded system module, never a package-controlled DLL.
    const auto base=GetModuleHandleW(L"kernelbase.dll");if(!base)return false;
    unbiased_clock=reinterpret_cast<PreciseClock>(GetProcAddress(base,"QueryUnbiasedInterruptTimePrecise"));
    elapsed_clock=reinterpret_cast<PreciseClock>(GetProcAddress(base,"QueryInterruptTimePrecise"));
    return unbiased_clock && elapsed_clock;
}
// SystemClock.uptime* and System.nanoTime must be one clock, as on Android
// (both CLOCK_MONOTONIC): Choreographer posts each frame at the vsync's
// System.nanoTime value read as an uptimeMillis time. libcore's nanoTime is
// clock_gettime(CLOCK_MONOTONIC) (the C runtime's, QueryPerformanceCounter);
// the unbiased interrupt time stops while the PC sleeps, so after a laptop
// slept the two drifted by the sleep and the first frame of every window was
// posted that far in the future (seen on the owner's PC).
jlong uptime_nanos() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC,&now);
    return static_cast<jlong>(now.tv_sec)*INT64_C(1000000000)+now.tv_nsec;
}
// The time this PC slept since boot, by Windows' interrupt clocks
// (diagnostics).
jlong unbiased_gap_millis() {
    ULONGLONG with_sleep=0,without_sleep=0;elapsed_clock(&with_sleep);unbiased_clock(&without_sleep);
    return with_sleep>without_sleep ? static_cast<jlong>((with_sleep-without_sleep)/10000) : 0;
}
jlong uptime_millis(){return uptime_nanos()/1000000;}
// elapsedRealtime is uptime plus the time the PC slept, as on Android
// (CLOCK_BOOTTIME = CLOCK_MONOTONIC + suspend): the sleep is what Windows'
// interrupt time counts beyond its unbiased interrupt time.
jlong elapsed_nanos() {
    ULONGLONG with_sleep=0,without_sleep=0;elapsed_clock(&with_sleep);unbiased_clock(&without_sleep);
    const jlong slept=with_sleep>without_sleep ? static_cast<jlong>((with_sleep-without_sleep)*100) : 0;
    return uptime_nanos()+slept;
}
jlong elapsed_millis(){return elapsed_nanos()/1000000;}
jlong thread_micros() {
    FILETIME created{},exited{},kernel{},user{};
    if(!GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user))return -1;
    ULARGE_INTEGER k{},u{};k.LowPart=kernel.dwLowDateTime;k.HighPart=kernel.dwHighDateTime;
    u.LowPart=user.dwLowDateTime;u.HighPart=user.dwHighDateTime;
    return static_cast<jlong>((k.QuadPart+u.QuadPart)/10);
}
jlong thread_millis(){const auto value=thread_micros();return value<0 ? value : value/1000;}
jlong wall_micros(){FILETIME time{};GetSystemTimePreciseAsFileTime(&time);ULARGE_INTEGER ticks{};ticks.LowPart=time.dwLowDateTime;ticks.HighPart=time.dwHighDateTime;return static_cast<jlong>(ticks.QuadPart/10)-INT64_C(11644473600000000);}
jboolean log_loggable(JNIEnv* env,jclass,jstring tag,jint level) {
    if(!tag)return JNI_FALSE;
    const char* text=env->GetStringUTFChars(tag,nullptr);if(!text)return JNI_FALSE;
    const auto result=__android_log_is_loggable(level,text,ANDROID_LOG_INFO);
    env->ReleaseStringUTFChars(tag,text);return result ? JNI_TRUE : JNI_FALSE;
}
jint log_print(JNIEnv* env,jclass,jint buffer,jint priority,jstring tag,jstring message) {
    if(!message){fail(env,"java/lang/NullPointerException","println needs a message");return -1;}
    if(buffer<0 || buffer>=LOG_ID_MAX){fail(env,"java/lang/IllegalArgumentException","invalid log buffer");return -1;}
    const char* label=tag ? env->GetStringUTFChars(tag,nullptr) : nullptr;
    if(tag && !label)return -1;
    const char* text=env->GetStringUTFChars(message,nullptr);
    const auto result=text ? __android_log_buf_write(buffer,priority,label,text) : -1;
    if(text)env->ReleaseStringUTFChars(message,text);
    if(label)env->ReleaseStringUTFChars(tag,label);return result;
}
jint log_payload(JNIEnv*,jclass){return LOGGER_ENTRY_MAX_PAYLOAD;}
JNINativeMethod property_methods[]={
    MAKE_JNI_FAST_NATIVE_METHOD("native_get","(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",property_get),
    MAKE_JNI_FAST_NATIVE_METHOD("native_get_int","(Ljava/lang/String;I)I",property_int),
    MAKE_JNI_FAST_NATIVE_METHOD("native_get_long","(Ljava/lang/String;J)J",property_long),
    MAKE_JNI_FAST_NATIVE_METHOD("native_get_boolean","(Ljava/lang/String;Z)Z",property_boolean),
    MAKE_JNI_FAST_NATIVE_METHOD("native_find","(Ljava/lang/String;)J",property_find),
    MAKE_JNI_FAST_NATIVE_METHOD("native_get","(J)Ljava/lang/String;",property_handle_get),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_get_int","(JI)I",property_handle_int),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_get_long","(JJ)J",property_handle_long),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_get_boolean","(JZ)Z",property_handle_boolean),
    MAKE_JNI_NATIVE_METHOD("native_set","(Ljava/lang/String;Ljava/lang/String;)V",property_set),
    MAKE_JNI_NATIVE_METHOD("native_add_change_callback","()V",property_add_callback),
    MAKE_JNI_NATIVE_METHOD("native_report_sysprop_change","()V",property_report)
};
JNINativeMethod clock_methods[]={
    MAKE_JNI_CRITICAL_NATIVE_METHOD("uptimeMillis","()J",uptime_millis),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("uptimeNanos","()J",uptime_nanos),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("elapsedRealtime","()J",elapsed_millis),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("elapsedRealtimeNanos","()J",elapsed_nanos),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("currentThreadTimeMillis","()J",thread_millis),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("currentThreadTimeMicro","()J",thread_micros),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("currentTimeMicro","()J",wall_micros)
};
JNINativeMethod log_methods[]={
    MAKE_JNI_FAST_NATIVE_METHOD("isLoggable","(Ljava/lang/String;I)Z",log_loggable),
    MAKE_JNI_NATIVE_METHOD("println_native","(IILjava/lang/String;Ljava/lang/String;)I",log_print),
    MAKE_JNI_NATIVE_METHOD("logger_entry_max_payload_native","()I",log_payload)
};
// android.util.EventLog: the Framework writes binary system events (for example
// ServiceManager's slow-call event). AndroDos has no event-log buffer yet, so
// writes are accepted and dropped (0 bytes written, as liblog reports when
// nothing is stored), and reads fail with IOException rather than return an
// empty, seemingly complete history.
jint event_int(JNIEnv*,jclass,jint,jint){return 0;}
jint event_long(JNIEnv*,jclass,jint,jlong){return 0;}
jint event_float(JNIEnv*,jclass,jint,jfloat){return 0;}
jint event_string(JNIEnv*,jclass,jint,jstring){return 0;}
jint event_list(JNIEnv*,jclass,jint,jobjectArray){return 0;}
void event_unavailable(JNIEnv* env) {
    auto type=env->FindClass("java/io/IOException");
    if(type){env->ThrowNew(type,"The Android event log is not available on AndroDos");env->DeleteLocalRef(type);}
}
void event_read(JNIEnv* env,jclass,jintArray,jobject){event_unavailable(env);}
void event_read_wrapping(JNIEnv* env,jclass,jintArray,jlong,jobject){event_unavailable(env);}
JNINativeMethod event_methods[]={
    MAKE_JNI_NATIVE_METHOD("writeEvent","(II)I",event_int),
    MAKE_JNI_NATIVE_METHOD("writeEvent","(IJ)I",event_long),
    MAKE_JNI_NATIVE_METHOD("writeEvent","(IF)I",event_float),
    MAKE_JNI_NATIVE_METHOD("writeEvent","(ILjava/lang/String;)I",event_string),
    MAKE_JNI_NATIVE_METHOD("writeEvent","(I[Ljava/lang/Object;)I",event_list),
    MAKE_JNI_NATIVE_METHOD("readEvents","([ILjava/util/Collection;)V",event_read),
    MAKE_JNI_NATIVE_METHOD("readEventsOnWrapping","([IJLjava/util/Collection;)V",event_read_wrapping)
};
// android.os.Process.setArgV0Native: Linux rewrites argv[0] so tools such as
// ps show the app's process name. A Windows process has no equivalent label;
// the name is what the app reads from its own /proc/self/cmdline.
void process_set_argv0(JNIEnv* env,jclass,jstring name) {
    if(!name)return;
    const char* text=env->GetStringUTFChars(name,nullptr);if(!text)return;
    adr_proc::set_process_name(text);env->ReleaseStringUTFChars(name,text);
}
// Thread scheduling. Linux tids are Windows thread IDs here (Os.gettid is
// GetCurrentThreadId). Only threads of this process are accepted, as Android
// apps may only adjust their own threads. Windows has no cgroup scheduling
// groups, so every thread reports THREAD_GROUP_DEFAULT (-1, SP_DEFAULT).
// Nice values map onto Windows thread priorities; the requested nice value is
// remembered so getThreadPriority returns what the app set.
std::mutex nice_lock;
std::unordered_map<DWORD,jint> nice_values;
void process_exception(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
HANDLE own_thread(JNIEnv* env,jint tid,DWORD access) {
    HANDLE thread=tid>0?OpenThread(access|THREAD_QUERY_LIMITED_INFORMATION,FALSE,static_cast<DWORD>(tid)):nullptr;
    if(thread && GetProcessIdOfThread(thread)==GetCurrentProcessId())return thread;
    if(thread)CloseHandle(thread);
    process_exception(env,"java/lang/IllegalArgumentException","Given thread does not exist");return nullptr;
}
int windows_priority(jint nice) {
    if(nice<=-10)return THREAD_PRIORITY_HIGHEST;
    if(nice<=-4)return THREAD_PRIORITY_ABOVE_NORMAL;
    if(nice<10)return THREAD_PRIORITY_NORMAL;
    if(nice<19)return THREAD_PRIORITY_BELOW_NORMAL;
    return THREAD_PRIORITY_LOWEST;
}
jint process_get_group(JNIEnv* env,jclass,jint tid) {
    HANDLE thread=own_thread(env,tid,0);if(!thread)return 0;
    CloseHandle(thread);return -1;
}
void process_set_priority(JNIEnv* env,jclass,jint tid,jint nice) {
    if(nice<-20 || nice>19){process_exception(env,"java/lang/IllegalArgumentException","Priority out of range");return;}
    HANDLE thread=own_thread(env,tid,THREAD_SET_LIMITED_INFORMATION);if(!thread)return;
    const bool okay=SetThreadPriority(thread,windows_priority(nice))!=FALSE;CloseHandle(thread);
    if(!okay){process_exception(env,"java/lang/SecurityException","Thread priority change refused");return;}
    std::lock_guard<std::mutex> guard(nice_lock);nice_values[static_cast<DWORD>(tid)]=nice;
}
void process_set_own_priority(JNIEnv* env,jclass klass,jint nice) {
    process_set_priority(env,klass,static_cast<jint>(GetCurrentThreadId()),nice);
}
jint process_get_priority(JNIEnv* env,jclass,jint tid) {
    HANDLE thread=own_thread(env,tid,0);if(!thread)return 0;
    CloseHandle(thread);
    std::lock_guard<std::mutex> guard(nice_lock);
    const auto found=nice_values.find(static_cast<DWORD>(tid));return found==nice_values.end()?0:found->second;
}
// Process.getElapsedCpuTime: the process's CPU time (user and kernel) in
// milliseconds, as android_util_Process.cpp reads CLOCK_PROCESS_CPUTIME_ID
// (Element's startup asks for it, matrix run 49305481314).
jlong process_elapsed_cpu_time(JNIEnv*,jclass) {
    FILETIME created{},exited{},kernel{},user{};
    if(!GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user))return 0;
    auto ticks=[](const FILETIME& t){return (static_cast<uint64_t>(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    return static_cast<jlong>((ticks(kernel)+ticks(user))/10000);  // 100 ns units to milliseconds
}
// Process.setCanSelfBackground: android_util_Process.cpp acts only when
// built with GUARD_THREAD_PRIORITY, which release builds are not, so the
// original does nothing. com.android.server.ServiceThread calls it when it
// starts (DefaultPermissionGrantPolicy's thread, art/framework/SYSTEM-APPS.md).
void process_set_can_self_background(JNIEnv*,jclass,jboolean) {}
// android.os.Debug's native heap figures (android_os_Debug.cpp: mallinfo's
// usmblks, uordblks and fordblks): the native heap of an app process is its
// C library's malloc, so they come from the original libc.so's mallinfo when
// the app's ELF code has loaded it (app_native.cpp), else 0 (no native heap
// in use by app code). Mindustry shows them in its HUD (matrix run 49393741511).
}  // namespace
bool AndroDosAppNativeHeap(uint64_t out[3]);
namespace {
jlong debug_native_heap(int which) {uint64_t values[3]{};return AndroDosAppNativeHeap(values)?static_cast<jlong>(values[which]):0;}
jlong debug_heap_size(JNIEnv*,jclass){return debug_native_heap(0);}
jlong debug_heap_allocated(JNIEnv*,jclass){return debug_native_heap(1);}
jlong debug_heap_free(JNIEnv*,jclass){return debug_native_heap(2);}
JNINativeMethod debug_methods[]={
    MAKE_JNI_NATIVE_METHOD("getNativeHeapSize","()J",debug_heap_size),
    MAKE_JNI_NATIVE_METHOD("getNativeHeapAllocatedSize","()J",debug_heap_allocated),
    MAKE_JNI_NATIVE_METHOD("getNativeHeapFreeSize","()J",debug_heap_free)
};
JNINativeMethod process_methods[]={
    MAKE_JNI_NATIVE_METHOD("setArgV0Native","(Ljava/lang/String;)V",process_set_argv0),
    MAKE_JNI_NATIVE_METHOD("getProcessGroup","(I)I",process_get_group),
    MAKE_JNI_NATIVE_METHOD("setThreadPriority","(II)V",process_set_priority),
    MAKE_JNI_NATIVE_METHOD("setThreadPriority","(I)V",process_set_own_priority),
    MAKE_JNI_NATIVE_METHOD("getThreadPriority","(I)I",process_get_priority),
    MAKE_JNI_NATIVE_METHOD("getElapsedCpuTime","()J",process_elapsed_cpu_time),
    MAKE_JNI_NATIVE_METHOD("setCanSelfBackground","(Z)V",process_set_can_self_background)
};
// com.android.internal.os.ClassLoaderFactory: on a device libnativeloader
// creates a linker namespace that limits which .so files an app class loader
// may open. Windows has no linker namespaces. The Windows ART loader accepts
// only absolute paths or the engine's own library names, and the AppContainer
// limits what the process can read; loading an APK's own native libraries is
// A4 work. Creating the namespace therefore succeeds (null: no error).
jstring classloader_namespace(JNIEnv*,jclass,jobject,jint,jstring,jstring,jboolean,jstring,jstring){return nullptr;}
JNINativeMethod classloader_methods[]={
    MAKE_JNI_NATIVE_METHOD("createClassloaderNamespace",
        "(Ljava/lang/ClassLoader;ILjava/lang/String;Ljava/lang/String;ZLjava/lang/String;Ljava/lang/String;)Ljava/lang/String;",
        classloader_namespace)
};
// android.os.incremental.IncrementalManager, as on a device whose files are
// not on IncFS (frameworks/base core/jni android_os_incremental: the incfs
// queries fail, so no path or fd is incremental and no file has a v4
// signature). Windows has no IncFS. ApkSignatureVerifier asks for an APK's
// v4 signature first and, finding none, verifies its v3/v2 signing block
// (art/framework/SPLIT-APK.md: split APK sets are verified).
jboolean incremental_enabled(JNIEnv*,jclass){return JNI_FALSE;}
jboolean incremental_v2(JNIEnv*,jclass){return JNI_FALSE;}
jboolean incremental_path(JNIEnv*,jclass,jstring){return JNI_FALSE;}
jboolean incremental_fd(JNIEnv*,jclass,jint){return JNI_FALSE;}
jbyteArray incremental_signature(JNIEnv*,jclass,jstring){return nullptr;}
JNINativeMethod incremental_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeIsEnabled","()Z",incremental_enabled),
    MAKE_JNI_NATIVE_METHOD("nativeIsV2Available","()Z",incremental_v2),
    MAKE_JNI_NATIVE_METHOD("nativeIsIncrementalPath","(Ljava/lang/String;)Z",incremental_path),
    MAKE_JNI_NATIVE_METHOD("nativeIsIncrementalFd","(I)Z",incremental_fd),
    MAKE_JNI_NATIVE_METHOD("nativeUnsafeGetFileSignature","(Ljava/lang/String;)[B",incremental_signature)
};
template<size_t N>bool bind(JNIEnv* env,const char* name,const JNINativeMethod (&methods)[N]) {
    auto type=env->FindClass(name);if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,N)==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
}
bool AndroDosRegisterFrameworkTrace(JNIEnv*);
bool AndroDosRegisterFrameworkSharedMemory(JNIEnv*);
bool AndroDosRegisterFrameworkDisplay(JNIEnv*);
bool AndroDosRegisterFrameworkSurface(JNIEnv*);
bool AndroDosRegisterFrameworkParcel(JNIEnv*);
bool AndroDosRegisterFrameworkInput(JNIEnv*);
bool AndroDosRegisterFrameworkMotion(JNIEnv*);
bool AndroDosRegisterFrameworkKeys(JNIEnv*);
bool AndroDosRegisterFrameworkVelocity(JNIEnv*);
bool AndroDosRegisterFrameworkFileObserver(JNIEnv*);
bool AndroDosRegisterFrameworkWebView(JNIEnv*);
// SystemClock.uptimeNanos for engine components (input event times).
int64_t AndroDosUptimeNanos(){return uptime_nanos();}

bool AndroDosRegisterFrameworkServices(JNIEnv* env) {
    return initialize_clocks() && bind(env,"android/os/SystemProperties",property_methods) &&
           bind(env,"android/os/SystemClock",clock_methods) &&
           bind(env,"android/util/Log",log_methods) &&
           bind(env,"android/util/EventLog",event_methods) &&
           bind(env,"android/os/Process",process_methods) &&
           bind(env,"android/os/Debug",debug_methods) &&
           bind(env,"com/android/internal/os/ClassLoaderFactory",classloader_methods) &&
           bind(env,"android/os/incremental/IncrementalManager",incremental_methods) &&
           AndroDosRegisterFrameworkTrace(env) &&
           AndroDosRegisterFrameworkSharedMemory(env) &&
           AndroDosRegisterFrameworkDisplay(env) &&
           AndroDosRegisterFrameworkParcel(env) &&
           AndroDosRegisterFrameworkSurface(env) &&
           AndroDosRegisterFrameworkMotion(env) &&
           AndroDosRegisterFrameworkKeys(env) &&
           AndroDosRegisterFrameworkVelocity(env) &&
           AndroDosRegisterFrameworkFileObserver(env) &&
           AndroDosRegisterFrameworkWebView(env) &&
           AndroDosRegisterFrameworkInput(env);
}

// uptimeMillis and System.nanoTime are one clock (Choreographer posts each
// frame at a nanoTime value read as uptime): read them back to back, log the
// result and the time this PC slept, and refuse a drift. Run by the
// component probe and by every product run.
bool AndroDosCheckClocks(JNIEnv* env) {
    auto system=env->FindClass("java/lang/System");if(!system)return false;
    auto nano=env->GetStaticMethodID(system,"nanoTime","()J");if(!nano)return false;
    auto clock_type=env->FindClass("android/os/SystemClock");if(!clock_type)return false;
    auto uptime=env->GetStaticMethodID(clock_type,"uptimeMillis","()J");if(!uptime)return false;
    const auto uptime_now=env->CallStaticLongMethodA(clock_type,uptime,nullptr);
    const auto nano_now=env->CallStaticLongMethodA(system,nano,nullptr);if(env->ExceptionCheck())return false;
    env->DeleteLocalRef(system);env->DeleteLocalRef(clock_type);
    const auto drift=nano_now/1000000-uptime_now;
    std::fprintf(stderr,"ANDRODOS_CLOCKS uptime_ms=%lld uptime_vs_nanotime_ms=%lld sleep_excluded_ms=%lld\n",
                 static_cast<long long>(uptime_now),static_cast<long long>(drift),static_cast<long long>(unbiased_gap_millis()));
    std::fflush(stderr);
    return drift>=-50 && drift<=50;
}
bool AndroDosCheckFrameworkServices(JNIEnv* env) {
    auto type=env->FindClass("android/os/SystemProperties");if(!type)return false;
    auto get=env->GetStaticMethodID(type,"getInt","(Ljava/lang/String;I)I");if(!get)return false;
    auto key=env->NewStringUTF("ro.build.version.sdk");if(!key)return false;
    jvalue args[2]{};args[0].l=key;args[1].i=-7;
    const auto sdk=env->CallStaticIntMethodA(type,get,args);if(env->ExceptionCheck() || sdk!=36)return false;
    env->DeleteLocalRef(key);key=env->NewStringUTF("androdos.required.missing.property");if(!key)return false;
    args[0].l=key;args[1].i=731;
    if(env->CallStaticIntMethodA(type,get,args)!=731 || env->ExceptionCheck())return false;
    auto set=env->GetStaticMethodID(type,"set","(Ljava/lang/String;Ljava/lang/String;)V");if(!set)return false;
    auto value=env->NewStringUTF("forbidden");if(!value)return false;
    jvalue write[2]{};write[0].l=key;write[1].l=value;env->CallStaticVoidMethodA(type,set,write);
    if(!env->ExceptionCheck())return false;
    auto denied=env->ExceptionOccurred();env->ExceptionClear();
    auto security=env->FindClass("java/lang/SecurityException");if(!security)return false;
    const bool rejected=env->IsInstanceOf(denied,security);
    env->DeleteLocalRef(security);env->DeleteLocalRef(denied);env->DeleteLocalRef(value);env->DeleteLocalRef(key);env->DeleteLocalRef(type);
    if(!rejected || env->ExceptionCheck())return false;
    type=env->FindClass("android/os/Build$VERSION");if(!type)return false;
    auto sdk_field=env->GetStaticFieldID(type,"SDK_INT","I");if(!sdk_field)return false;
    auto full_field=env->GetStaticFieldID(type,"SDK_INT_FULL","I");if(!full_field)return false;
    auto resource_field=env->GetStaticFieldID(type,"RESOURCES_SDK_INT","I");if(!resource_field)return false;
    auto active_field=env->GetStaticFieldID(type,"ACTIVE_CODENAMES","[Ljava/lang/String;");if(!active_field)return false;
    auto active=static_cast<jobjectArray>(env->GetStaticObjectField(type,active_field));if(!active)return false;
    const bool version_checked=env->GetStaticIntField(type,sdk_field)==36 && env->GetStaticIntField(type,full_field)==3600000
        && env->GetStaticIntField(type,resource_field)==36 && env->GetArrayLength(active)==0;
    env->DeleteLocalRef(active);
    env->DeleteLocalRef(type);if(!version_checked || env->ExceptionCheck())return false;
    type=env->FindClass("android/os/SystemClock");if(!type)return false;
    auto uptime=env->GetStaticMethodID(type,"uptimeMillis","()J");if(!uptime)return false;
    auto elapsed=env->GetStaticMethodID(type,"elapsedRealtime","()J");if(!elapsed)return false;
    const auto before=env->CallStaticLongMethodA(type,uptime,nullptr);if(env->ExceptionCheck())return false;
    Sleep(20);
    const auto after=env->CallStaticLongMethodA(type,uptime,nullptr);if(env->ExceptionCheck())return false;
    const auto elapsed_value=env->CallStaticLongMethodA(type,elapsed,nullptr);if(env->ExceptionCheck())return false;
    env->DeleteLocalRef(type);
    // JNI critical natives must actually dispatch through the SysV bridge and
    // return the Windows monotonic domain, not a fixed bootstrap value.
    const auto native_uptime=uptime_millis();
    return before>=0 && after>=before+10 && after<=native_uptime &&
           native_uptime-after<1000 && elapsed_value>=after && AndroDosCheckClocks(env);
}
