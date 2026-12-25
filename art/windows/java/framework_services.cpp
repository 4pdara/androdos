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
#include <psapi.h>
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
#include "guest_arm64.hpp"
#include "guest_arm32.hpp"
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
    const char* value=property?androdos::system_property_value(*property,adr_arm32::active() || adr_arm32::requested()?androdos::AppAbi::arm32:
        adr_arm64::active() || adr_arm64::requested()?androdos::AppAbi::arm64:androdos::AppAbi::x86_64):nullptr;
    if(value && *value)return env->NewStringUTF(value);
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
// elapsedRealtime counts the time the PC slept. QueryPerformanceCounter does
// so already (that is what drifted above), so it is the same clock, as it is
// for native code (bionic_runtime.cpp, CLOCK_BOOTTIME). Adding the sleep, as
// before, counted it twice: a timer ended early by as long as the PC slept.
jlong elapsed_nanos() {return uptime_nanos();}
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
// A Bluetooth address (AA:BB:CC:DD:EE:FF) does not reach the log: the
// Framework itself prints a device's when an app connects to it.
std::string without_address(const char* text) {
    std::string result(text);
    const auto digit=[](char c){return (c>='0' && c<='9') || (c>='a' && c<='f') || (c>='A' && c<='F');};
    for(size_t at=result.find(':');at!=std::string::npos;at=result.find(':',at+1)) {
        if(at<2 || result.size()-at<15)continue;
        bool address=true;
        for(size_t i=0;address && i<17;++i)address=i%3==2 ? result[at-2+i]==':' : digit(result[at-2+i]);
        if(address)result.replace(at-2,17,"(address)");
    }
    return result;
}
jint log_print(JNIEnv* env,jclass,jint buffer,jint priority,jstring tag,jstring message) {
    if(!message){fail(env,"java/lang/NullPointerException","println needs a message");return -1;}
    if(buffer<0 || buffer>=LOG_ID_MAX){fail(env,"java/lang/IllegalArgumentException","invalid log buffer");return -1;}
    const char* label=tag ? env->GetStringUTFChars(tag,nullptr) : nullptr;
    if(tag && !label)return -1;
    const char* text=env->GetStringUTFChars(message,nullptr);
    const auto result=text ? __android_log_buf_write(buffer,priority,label,without_address(text).c_str()) : -1;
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
void AndroDosAppEndsItself(int signal);  // framework_probe.cpp
namespace {
// Process.sendSignal and killProcess: only to the app's own process; anything
// else is dropped, as the kernel refuses another app's (the original logs it).
void process_send_signal(JNIEnv*,jclass,jint pid,jint signal) {
    if(pid!=static_cast<jint>(GetCurrentProcessId()))return;
    if(signal==9 || signal==15 || signal==2)AndroDosAppEndsItself(signal);
    if(signal==3)return;  // SIGQUIT asks ART for a thread dump
    if(signal>0 && signal<=64)TerminateProcess(GetCurrentProcess(),128+static_cast<UINT>(signal));
}
jlong process_total_memory(JNIEnv*,jclass){MEMORYSTATUSEX m{};m.dwLength=sizeof(m);return GlobalMemoryStatusEx(&m)?static_cast<jlong>(m.ullTotalPhys):0;}
jlong process_free_memory(JNIEnv*,jclass){MEMORYSTATUSEX m{};m.dwLength=sizeof(m);return GlobalMemoryStatusEx(&m)?static_cast<jlong>(m.ullAvailPhys):0;}
jint process_no_id(JNIEnv*,jclass,jstring){return -1;}  // no such user or group
jint process_get_scheduler(JNIEnv* env,jclass,jint tid){HANDLE thread=own_thread(env,tid,0);if(thread)CloseHandle(thread);return 0;}  // SCHED_OTHER
void process_set_scheduler(JNIEnv* env,jclass,jint,jint policy,jint) {
    if(policy!=0)process_exception(env,"java/lang/SecurityException","No permission to change the scheduling policy");
}
void process_set_group(JNIEnv*,jclass,jint,jint) {}  // no scheduling groups (getProcessGroup)
jintArray process_exclusive_cores(JNIEnv* env,jclass){return env->NewIntArray(0);}
// android.os.Debug's memory figures, in KiB: what Windows counts for the
// process, its private bytes (PSS) and its working set (RSS). The native part
// is the app's C library heap; the rest is reported as "other".
struct Memory{jlong pss=0,rss=0;};
Memory process_memory() {
    PROCESS_MEMORY_COUNTERS_EX counters{};counters.cb=sizeof(counters);
    if(!K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),sizeof(counters)))return {};
    return {static_cast<jlong>(counters.PrivateUsage/1024),static_cast<jlong>(counters.WorkingSetSize/1024)};
}
jlong debug_heap_allocated(JNIEnv*,jclass);
void debug_memory_info(JNIEnv* env,jclass klass,jobject info) {
    if(!info){process_exception(env,"java/lang/NullPointerException","memoryInfo");return;}
    auto type=env->GetObjectClass(info);const auto memory=process_memory();
    const jint native=static_cast<jint>(std::min<jlong>(debug_heap_allocated(env,klass)/1024,memory.pss)),other=static_cast<jint>(memory.pss)-native;
    for(const auto& [name,value]:{std::pair{"nativePss",native},std::pair{"nativePrivateDirty",native},std::pair{"nativeRss",native},
                                  std::pair{"otherPss",other},std::pair{"otherPrivateDirty",other},std::pair{"otherRss",static_cast<jint>(std::max<jlong>(memory.rss-native,0))}}) {
        auto field=env->GetFieldID(type,name,"I");if(!field)return;
        env->SetIntField(info,field,value);
    }
}
jboolean debug_memory_info_of(JNIEnv* env,jclass klass,jint pid,jobject info) {
    if(pid!=static_cast<jint>(GetCurrentProcessId()))return JNI_FALSE;
    debug_memory_info(env,klass,info);return env->ExceptionCheck()?JNI_FALSE:JNI_TRUE;
}
jlong debug_pss(JNIEnv*,jclass){return process_memory().pss;}
jlong debug_rss(JNIEnv*,jclass){return process_memory().rss;}
void fill(JNIEnv* env,jlongArray out,std::initializer_list<jlong> values) {
    if(!out)return;
    const jsize length=env->GetArrayLength(out);std::vector<jlong> all(static_cast<size_t>(length));
    size_t i=0;for(jlong v:values)if(i<all.size())all[i++]=v;
    env->SetLongArrayRegion(out,0,length,all.data());
}
jlong debug_pss_of(JNIEnv* env,jclass,jint pid,jlongArray uss,jlongArray memtrack) {
    const auto memory=pid==static_cast<jint>(GetCurrentProcessId())?process_memory():Memory{};
    fill(env,uss,{memory.pss,0,memory.rss});fill(env,memtrack,{});return memory.pss;  // USS, swap PSS, RSS
}
jlong debug_rss_of(JNIEnv* env,jclass,jint pid,jlongArray memtrack){fill(env,memtrack,{});return pid==static_cast<jint>(GetCurrentProcessId())?process_memory().rss:0;}
void debug_mem_info(JNIEnv* env,jclass,jlongArray out) {  // MEMINFO_TOTAL, _FREE, _BUFFERS, _CACHED, then figures only a kernel has
    MEMORYSTATUSEX m{};m.dwLength=sizeof(m);GlobalMemoryStatusEx(&m);
    const jlong available=static_cast<jlong>(m.ullAvailPhys/1024);
    fill(env,out,{static_cast<jlong>(m.ullTotalPhys/1024),available,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,available});
}
jint debug_no_objects(JNIEnv*,jclass){return 0;}
jlong debug_no_figure(JNIEnv*,jclass){return -1;}
jboolean debug_no(JNIEnv*,jclass){return JNI_FALSE;}
void debug_dump_nothing(JNIEnv*,jclass,jobject) {}
jboolean debug_dump_timeout(JNIEnv*,jclass,jint,jstring,jint){return JNI_FALSE;}
jstring debug_unreachable(JNIEnv* env,jclass,jint,jboolean){return env->NewStringUTF("");}
jlong debug_native_heap(int which) {uint64_t values[3]{};return AndroDosAppNativeHeap(values)?static_cast<jlong>(values[which]):0;}
jlong debug_heap_size(JNIEnv*,jclass){return debug_native_heap(0);}
jlong debug_heap_allocated(JNIEnv*,jclass){return debug_native_heap(1);}
jlong debug_heap_free(JNIEnv*,jclass){return debug_native_heap(2);}
JNINativeMethod debug_methods[]={
    MAKE_JNI_NATIVE_METHOD("getNativeHeapSize","()J",debug_heap_size),
    MAKE_JNI_NATIVE_METHOD("getNativeHeapAllocatedSize","()J",debug_heap_allocated),
    MAKE_JNI_NATIVE_METHOD("getNativeHeapFreeSize","()J",debug_heap_free),
    MAKE_JNI_NATIVE_METHOD("getMemoryInfo","(Landroid/os/Debug$MemoryInfo;)V",debug_memory_info),
    MAKE_JNI_NATIVE_METHOD("getMemoryInfo","(ILandroid/os/Debug$MemoryInfo;)Z",debug_memory_info_of),
    MAKE_JNI_NATIVE_METHOD("getPss","()J",debug_pss),
    MAKE_JNI_NATIVE_METHOD("getPss","(I[J[J)J",debug_pss_of),
    MAKE_JNI_NATIVE_METHOD("getRss","()J",debug_rss),
    MAKE_JNI_NATIVE_METHOD("getRss","(I[J)J",debug_rss_of),
    MAKE_JNI_NATIVE_METHOD("getMemInfo","([J)V",debug_mem_info),
    MAKE_JNI_NATIVE_METHOD("dumpNativeHeap","(Ljava/io/FileDescriptor;)V",debug_dump_nothing),
    MAKE_JNI_NATIVE_METHOD("dumpNativeMallocInfo","(Ljava/io/FileDescriptor;)V",debug_dump_nothing),
    MAKE_JNI_NATIVE_METHOD("getBinderSentTransactions","()I",debug_no_objects),
    MAKE_JNI_NATIVE_METHOD("getBinderReceivedTransactions","()I",debug_no_objects),
    MAKE_JNI_NATIVE_METHOD("getBinderLocalObjectCount","()I",debug_no_objects),
    MAKE_JNI_NATIVE_METHOD("getBinderProxyObjectCount","()I",debug_no_objects),
    MAKE_JNI_NATIVE_METHOD("getBinderDeathObjectCount","()I",debug_no_objects),
    MAKE_JNI_NATIVE_METHOD("dumpJavaBacktraceToFileTimeout","(ILjava/lang/String;I)Z",debug_dump_timeout),
    MAKE_JNI_NATIVE_METHOD("dumpNativeBacktraceToFileTimeout","(ILjava/lang/String;I)Z",debug_dump_timeout),
    MAKE_JNI_NATIVE_METHOD("getUnreachableMemory","(IZ)Ljava/lang/String;",debug_unreachable),
    MAKE_JNI_NATIVE_METHOD("getZramFreeKb","()J",debug_no_figure),
    MAKE_JNI_NATIVE_METHOD("getGpuTotalUsageKb","()J",debug_no_figure),
    MAKE_JNI_NATIVE_METHOD("getGpuPrivateMemoryKb","()J",debug_no_figure),
    MAKE_JNI_NATIVE_METHOD("getDmabufTotalExportedKb","()J",debug_no_figure),
    MAKE_JNI_NATIVE_METHOD("getDmabufMappedSizeKb","()J",debug_no_figure),
    MAKE_JNI_NATIVE_METHOD("isVmapStack","()Z",debug_no),
    MAKE_JNI_NATIVE_METHOD("logAllocatorStats","()Z",debug_no)
};
JNINativeMethod process_methods[]={
    MAKE_JNI_NATIVE_METHOD("setArgV0Native","(Ljava/lang/String;)V",process_set_argv0),
    MAKE_JNI_NATIVE_METHOD("getProcessGroup","(I)I",process_get_group),
    MAKE_JNI_NATIVE_METHOD("setThreadPriority","(II)V",process_set_priority),
    MAKE_JNI_NATIVE_METHOD("setThreadPriority","(I)V",process_set_own_priority),
    MAKE_JNI_NATIVE_METHOD("getThreadPriority","(I)I",process_get_priority),
    MAKE_JNI_NATIVE_METHOD("getElapsedCpuTime","()J",process_elapsed_cpu_time),
    MAKE_JNI_NATIVE_METHOD("setCanSelfBackground","(Z)V",process_set_can_self_background),
    MAKE_JNI_NATIVE_METHOD("sendSignal","(II)V",process_send_signal),
    MAKE_JNI_NATIVE_METHOD("sendSignalQuiet","(II)V",process_send_signal),
    MAKE_JNI_NATIVE_METHOD("getTotalMemory","()J",process_total_memory),
    MAKE_JNI_NATIVE_METHOD("getFreeMemory","()J",process_free_memory),
    MAKE_JNI_NATIVE_METHOD("getUidForName","(Ljava/lang/String;)I",process_no_id),
    MAKE_JNI_NATIVE_METHOD("getGidForName","(Ljava/lang/String;)I",process_no_id),
    MAKE_JNI_NATIVE_METHOD("getThreadScheduler","(I)I",process_get_scheduler),
    MAKE_JNI_NATIVE_METHOD("setThreadScheduler","(III)V",process_set_scheduler),
    MAKE_JNI_NATIVE_METHOD("setThreadGroup","(II)V",process_set_group),
    MAKE_JNI_NATIVE_METHOD("setThreadGroupAndCpuset","(II)V",process_set_group),
    MAKE_JNI_NATIVE_METHOD("setProcessGroup","(II)V",process_set_group),
    MAKE_JNI_NATIVE_METHOD("getExclusiveCores","()[I",process_exclusive_cores)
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
// What this engine has no hardware or service for, answered as a device
// without it answers: a tone generator that cannot start (its constructor's
// documented RuntimeException, which apps catch), no hint manager
// (getSystemService returns null) and an old Movie that does not decode (null).
void tone_setup(JNIEnv* env,jobject,jint,jint,jstring){process_exception(env,"java/lang/RuntimeException","Init failed");}
jboolean tone_start(JNIEnv*,jobject,jint,jint){return JNI_FALSE;}
void tone_nothing(JNIEnv*,jobject) {}
jint tone_session(JNIEnv*,jobject){return 0;}
JNINativeMethod tone_methods[]={
    MAKE_JNI_NATIVE_METHOD("native_setup","(IILjava/lang/String;)V",tone_setup),
    MAKE_JNI_NATIVE_METHOD("startTone","(II)Z",tone_start),
    MAKE_JNI_NATIVE_METHOD("stopTone","()V",tone_nothing),
    MAKE_JNI_NATIVE_METHOD("release","()V",tone_nothing),
    MAKE_JNI_NATIVE_METHOD("native_finalize","()V",tone_nothing),
    MAKE_JNI_NATIVE_METHOD("getAudioSessionId","()I",tone_session)
};
jlong hint_manager(JNIEnv*,jclass){return 0;}
jlong hint_rate(JNIEnv*,jclass,jlong){return -1;}
JNINativeMethod hint_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeAcquireManager","()J",hint_manager),
    MAKE_JNI_NATIVE_METHOD("nativeGetPreferredUpdateRateNanos","(J)J",hint_rate)
};
// Activity.getDlWarning: what the dynamic linker logged at startup, asked for
// each time an activity of a debuggable APK starts. Nothing.
jstring activity_dl_warning(JNIEnv*,jobject){return nullptr;}
JNINativeMethod activity_methods[]={MAKE_JNI_NATIVE_METHOD("getDlWarning","()Ljava/lang/String;",activity_dl_warning)};
jobject movie_asset(JNIEnv*,jclass,jlong){return nullptr;}
jobject movie_stream(JNIEnv*,jclass,jobject){return nullptr;}
jobject movie_bytes(JNIEnv*,jclass,jbyteArray,jint,jint){return nullptr;}
JNINativeMethod movie_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeDecodeAsset","(J)Landroid/graphics/Movie;",movie_asset),
    MAKE_JNI_NATIVE_METHOD("nativeDecodeStream","(Ljava/io/InputStream;)Landroid/graphics/Movie;",movie_stream),
    MAKE_JNI_NATIVE_METHOD("decodeByteArray","([BII)Landroid/graphics/Movie;",movie_bytes)
};
// PdfEditor (hidden) loads no library itself, as hwui has its natives on a
// device. Here they are in libpdfclient.so with PdfRenderer's (art/framework/
// PDF-HOST.md), which is loaded when a PDF is first opened: this stands in for
// nativeOpen until then. The library's JNI_OnLoad puts the real ones in place.
jlong pdf_editor_open(JNIEnv* env,jclass type,jint fd,jlong size) {
    static thread_local bool loading=false;
    if(loading){fail(env,"java/lang/UnsupportedOperationException","PDF support is missing");return 0;}
    auto proxy=env->FindClass("android/graphics/pdf/PdfDocumentProxy");if(!proxy)return 0;
    auto load=env->GetStaticMethodID(proxy,"loadLibPdf","()V");if(!load)return 0;
    env->CallStaticVoidMethodA(proxy,load,nullptr);env->DeleteLocalRef(proxy);if(env->ExceptionCheck())return 0;
    auto open=env->GetStaticMethodID(type,"nativeOpen","(IJ)J");if(!open)return 0;
    jvalue args[2]{};args[0].i=fd;args[1].j=size;
    loading=true;const jlong document=env->CallStaticLongMethodA(type,open,args);loading=false;
    return document;
}
const JNINativeMethod pdf_editor_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeOpen","(IJ)J",pdf_editor_open)
};
template<size_t N>bool bind(JNIEnv* env,const char* name,const JNINativeMethod (&methods)[N]) {
    auto type=env->FindClass(name);if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,N)==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
}
bool AndroDosRegisterFrameworkTrace(JNIEnv*);
bool AndroDosRegisterFrameworkProcess(JNIEnv*);
bool AndroDosRegisterFrameworkLibcore(JNIEnv*);
bool AndroDosRegisterFrameworkSharedMemory(JNIEnv*);
// SharedMemory and MemoryFile live with the descriptors (owned_files.cpp, in
// libjavacore.so, which this module does not link).
static bool AndroDosRegisterFrameworkMemory(JNIEnv* env) {
    using Register=bool (*)(JNIEnv*);
    HMODULE javacore=GetModuleHandleW(L"libjavacore.so");
    auto bind_memory=javacore?reinterpret_cast<Register>(reinterpret_cast<void*>(GetProcAddress(javacore,"AndroDosGuestRegisterFrameworkMemory"))):nullptr;
    return bind_memory && bind_memory(env);
}
// LocalSocket's natives live with the sockets (owned_sockets.cpp), in the same module.
static bool AndroDosRegisterFrameworkLocalSocket(JNIEnv* env) {
    using Register=bool (*)(JNIEnv*);
    HMODULE javacore=GetModuleHandleW(L"libjavacore.so");
    auto bind_sockets=javacore?reinterpret_cast<Register>(reinterpret_cast<void*>(GetProcAddress(javacore,"AndroDosGuestRegisterLocalSocket"))):nullptr;
    return bind_sockets && bind_sockets(env);
}
bool AndroDosRegisterFrameworkDisplay(JNIEnv*);
bool AndroDosRegisterFrameworkSurface(JNIEnv*);
bool AndroDosRegisterFrameworkParcel(JNIEnv*);
bool AndroDosRegisterFrameworkInput(JNIEnv*);
bool AndroDosRegisterFrameworkMotion(JNIEnv*);
bool AndroDosRegisterFrameworkKeys(JNIEnv*);
bool AndroDosRegisterFrameworkVelocity(JNIEnv*);
bool AndroDosRegisterFrameworkFileObserver(JNIEnv*);
bool AndroDosRegisterFrameworkHardwareBuffer(JNIEnv*);
bool AndroDosRegisterFrameworkWebView(JNIEnv*);
bool AndroDosRegisterFrameworkNativeActivity(JNIEnv*);
// SystemClock.uptimeNanos for engine components (input event times).
int64_t AndroDosUptimeNanos(){return uptime_nanos();}

bool AndroDosRegisterFrameworkServices(JNIEnv* env) {
    return initialize_clocks() && bind(env,"android/os/SystemProperties",property_methods) &&
           bind(env,"android/os/SystemClock",clock_methods) &&
           bind(env,"android/util/Log",log_methods) &&
           bind(env,"android/util/EventLog",event_methods) &&
           bind(env,"android/os/Process",process_methods) &&
           bind(env,"android/os/Debug",debug_methods) &&
           bind(env,"android/media/ToneGenerator",tone_methods) &&
           bind(env,"android/os/PerformanceHintManager",hint_methods) &&
           bind(env,"android/graphics/Movie",movie_methods) &&
           bind(env,"android/app/Activity",activity_methods) &&
           bind(env,"android/graphics/pdf/PdfEditor",pdf_editor_methods) &&
           AndroDosRegisterFrameworkMemory(env) &&
           AndroDosRegisterFrameworkLocalSocket(env) &&
           bind(env,"com/android/internal/os/ClassLoaderFactory",classloader_methods) &&
           bind(env,"android/os/incremental/IncrementalManager",incremental_methods) &&
           AndroDosRegisterFrameworkTrace(env) &&
           AndroDosRegisterFrameworkProcess(env) &&
           AndroDosRegisterFrameworkLibcore(env) &&
           AndroDosRegisterFrameworkSharedMemory(env) &&
           AndroDosRegisterFrameworkDisplay(env) &&
           AndroDosRegisterFrameworkParcel(env) &&
           AndroDosRegisterFrameworkSurface(env) &&
           AndroDosRegisterFrameworkMotion(env) &&
           AndroDosRegisterFrameworkKeys(env) &&
           AndroDosRegisterFrameworkVelocity(env) &&
           AndroDosRegisterFrameworkFileObserver(env) &&
           AndroDosRegisterFrameworkHardwareBuffer(env) &&
           AndroDosRegisterFrameworkWebView(env) &&
           AndroDosRegisterFrameworkNativeActivity(env) &&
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
