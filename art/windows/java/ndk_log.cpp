// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// liblog.so's logger (system/logging's logger_write.cpp and properties.cpp):
// the app's own logger, aborter, minimum priority and default tag; and
// libsync.so and libnativehelper.so's descriptor functions. What reaches the
// default logger becomes an ANDRODOS_APP_LOG line of the app's log, where
// Android writes to logd.
#include "app_native.h"
#include "bionic_runtime.hpp"
#include "ndk_symbols.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#define SYSV __attribute__((sysv_abi))

namespace {
constexpr int kDefaultPriority=1,kVerbose=2,kSilent=8;     // ANDROID_LOG_DEFAULT, _VERBOSE, _SILENT
constexpr int kMain=0,kRadio=1,kSystem=3,kCrash=4,kDefaultBuffer=0x7fffffff;  // log_id_t
constexpr int kEPERM=1,kEBADF=9,kENOTTY=25;
struct LogMessage {size_t struct_size;int32_t buffer_id,priority;const char* tag;const char* file;uint32_t line;const char* message;};
using Logger=void (SYSV*)(const LogMessage*);
using Aborter=void (SYSV*)(const char*);

std::string* default_tag=nullptr;std::mutex tag_lock;  // never destroyed: threads log while the process exits
const char* tag_or_default(const char* tag) {
    if(tag)return tag;
    std::lock_guard<std::mutex> guard(tag_lock);
    if(!default_tag) {
        using Name=const char* (SYSV*)();
        const auto name=reinterpret_cast<Name>(AndroDosAppLibcSymbol("getprogname","p"));const char* text=name?name():nullptr;
        default_tag=new std::string(text?text:"");
    }
    return default_tag->c_str();
}
SYSV void set_default_tag(const char* tag) {
    std::lock_guard<std::mutex> guard(tag_lock);
    // A message under way may still hold the previous text, which is therefore kept.
    default_tag=new std::string(tag?tag:"");
}
SYSV void logd_logger(const LogMessage* m) {
    std::fprintf(stderr,"ANDRODOS_APP_LOG %d %s: %s\n",m->priority,m->tag?m->tag:"",m->message?m->message:"");std::fflush(stderr);
}
SYSV void stderr_logger(const LogMessage* m) {
    SYSTEMTIME now;GetLocalTime(&now);
    const char letter="XXVDIWEF"[m->priority<0?0:m->priority>=kSilent?7:m->priority];
    std::string place;if(m->file)place=std::string(m->file)+":"+std::to_string(m->line)+" ";
    std::fprintf(stderr,"%02d-%02d %02d:%02d:%02d.%03d %5lu %5lu %c %-8s: %s%s\n",now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,
        GetCurrentProcessId(),GetCurrentThreadId(),letter,m->tag?m->tag:" nullptr",place.c_str(),m->message?m->message:"");std::fflush(stderr);
}
[[noreturn]] SYSV void default_aborter(const char*) {
    std::fputs("ANDRODOS_APP_NATIVE __android_log_assert: the app aborts\n",stderr);std::fflush(stderr);
    TerminateProcess(GetCurrentProcess(),128+6);for(;;)Sleep(INFINITE);
}
std::atomic<int32_t> minimum_priority{kDefaultPriority};
std::atomic<Logger> logger{&logd_logger};
std::atomic<Aborter> aborter{reinterpret_cast<Aborter>(&default_aborter)};

SYSV int32_t set_minimum(int32_t priority){return minimum_priority.exchange(priority);}
SYSV int32_t get_minimum(){return minimum_priority;}
// No log.tag.* property is set here, so the minimum decides, else the caller's default.
SYSV int is_loggable(int priority,const char*,int fallback){const int32_t least=minimum_priority;return priority>=(least!=kDefaultPriority?least:fallback);}
SYSV int is_loggable_len(int priority,const char* tag,size_t,int fallback){return is_loggable(priority,tag,fallback);}
SYSV void set_logger(Logger value){logger=value;}
SYSV void set_aborter(Aborter value){aborter=value;}
SYSV void call_aborter(const char* message){aborter.load()(message);}
SYSV void write_log_message(LogMessage* m) {
    if(m->buffer_id!=kDefaultBuffer && m->buffer_id!=kMain && m->buffer_id!=kSystem && m->buffer_id!=kRadio && m->buffer_id!=kCrash)return;
    m->tag=tag_or_default(m->tag);
    logger.load()(m);
}
SYSV int buf_write(int buffer,int priority,const char* tag,const char* text){return AndroDosNdkLog(buffer,priority,tag,text);}

// libsync.so. The kernel's sync files (GPU fences) do not exist here: a descriptor that is open is
// not one, which SYNC_IOC_MERGE and SYNC_IOC_FILE_INFO answer with ENOTTY.
int not_a_fence(int fd){return adr_bionic::host_syscall(72,fd,1)<0?kEBADF:kENOTTY;}  // fcntl(F_GETFD)
SYSV int sync_merge(const char*,int a,int b) {
    const int first=not_a_fence(a);AndroDosAppSetErrno(first==kEBADF?first:not_a_fence(b)==kEBADF?kEBADF:first);return -1;
}
SYSV void* sync_info(int fd){AndroDosAppSetErrno(not_a_fence(fd));return nullptr;}
SYSV void sync_info_free(void*){}

// libnativehelper.so's file_descriptor_jni.h: java.io.FileDescriptor's number.
jfieldID descriptor_field(JNIEnv* env,jclass* type=nullptr) {
    static jclass found=[env]{jclass c=env->FindClass("java/io/FileDescriptor");jclass g=c?static_cast<jclass>(env->NewGlobalRef(c)):nullptr;if(c)env->DeleteLocalRef(c);return g;}();
    static const jfieldID field=found?env->GetFieldID(found,"descriptor","I"):nullptr;
    if(type)*type=found;
    return field;
}
SYSV jobject descriptor_create(JNIEnv* app) {
    JNIEnv* env=AndroDosAppRealEnv(app);jclass type=nullptr;
    if(!descriptor_field(env,&type))return nullptr;
    static const jmethodID init=env->GetMethodID(type,"<init>","()V");
    return init?env->NewObject(type,init):nullptr;
}
SYSV int descriptor_get(JNIEnv* app,jobject descriptor) {
    JNIEnv* env=AndroDosAppRealEnv(app);const jfieldID field=descriptor_field(env);
    return field && descriptor?env->GetIntField(descriptor,field):-1;
}
SYSV void descriptor_set(JNIEnv* app,jobject descriptor,int fd) {
    JNIEnv* env=AndroDosAppRealEnv(app);const jfieldID field=descriptor_field(env);
    if(field && descriptor)env->SetIntField(descriptor,field,fd);
}

const AdrNdkEntry kLogEntries[]={
    ADR_NDK_ENTRY("__android_log_buf_write",buf_write),ADR_NDK_ENTRY("__android_log_write_log_message",write_log_message),
    ADR_NDK_ENTRY("__android_log_set_logger",set_logger),ADR_NDK_ENTRY("__android_log_logd_logger",logd_logger),
    ADR_NDK_ENTRY("__android_log_stderr_logger",stderr_logger),ADR_NDK_ENTRY("__android_log_set_aborter",set_aborter),
    ADR_NDK_ENTRY("__android_log_call_aborter",call_aborter),ADR_NDK_ENTRY("__android_log_default_aborter",default_aborter),
    ADR_NDK_ENTRY("__android_log_is_loggable",is_loggable),ADR_NDK_ENTRY("__android_log_is_loggable_len",is_loggable_len),
    ADR_NDK_ENTRY("__android_log_set_minimum_priority",set_minimum),ADR_NDK_ENTRY("__android_log_get_minimum_priority",get_minimum),
    ADR_NDK_ENTRY("__android_log_set_default_tag",set_default_tag),
};
const AdrNdkEntry kSyncEntries[]={
    ADR_NDK_ENTRY("sync_merge",sync_merge),ADR_NDK_ENTRY("sync_file_info",sync_info),ADR_NDK_ENTRY("sync_file_info_free",sync_info_free),
};
const AdrNdkEntry kHelperEntries[]={
    ADR_NDK_ENTRY("AFileDescriptor_create",descriptor_create),ADR_NDK_ENTRY("AFileDescriptor_getFd",descriptor_get),
    ADR_NDK_ENTRY("AFileDescriptor_setFd",descriptor_set),
};
}

int AndroDosNdkLog(int buffer,int priority,const char* tag,const char* text) {
    if(!is_loggable(priority,tag,kVerbose))return -kEPERM;
    LogMessage message{sizeof(LogMessage),buffer,priority,tag,nullptr,0,text?text:""};
    write_log_message(&message);return 1;
}
void AndroDosNdkLogAbort(const char* tag,const char* text){AndroDosNdkLog(kMain,7,tag,text);call_aborter(text);default_aborter(text);}
void* AndroDosNdkLogSymbol(const char* name) noexcept {return AdrNdkFind(kLogEntries,name);}
void* AndroDosNdkSyncSymbol(const char* name) noexcept {return AdrNdkFind(kSyncEntries,name);}
void* AndroDosNdkHelperSymbol(const char* name) noexcept {return AdrNdkFind(kHelperEntries,name);}
