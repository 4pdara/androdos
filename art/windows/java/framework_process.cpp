// SPDX-License-Identifier: Apache-2.0
// Copyright 2006 The Android Open Source Project (read_proc_lines, parse_proc_line, get_pids: android_util_Process.cpp)
// Copyright 2026 AndroDos contributors
// The natives of android.os.Process that read files of /proc, those about
// other processes, and the small framework natives of services an app process
// has no part in: android.os.ServiceManager.waitForService, SecurityLog and
// the kernel's graphics memory figures of Debug. A file is what the app would
// read itself (guest_proc.cpp's, or one it can open); of the processes it sees
// its own, as an app does on a device (hidepid).
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <jni.h>
#include "absent_natives.h"
#include "guest_proc.h"
#include <nativehelper/jni_macros.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace adr_bionic{int64_t host_syscall(int64_t nr,int64_t a1,int64_t a2,int64_t a3,int64_t a4,int64_t a5,int64_t a6);}
void AndroDosAppEndsItself(int signal);  // framework_probe.cpp

namespace {
void throw_new(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
bool own(jint pid){return pid==static_cast<jint>(GetCurrentProcessId());}
bool utf8(JNIEnv* env,jstring value,std::string& out) {
    const char* text=env->GetStringUTFChars(value,nullptr);if(!text)return false;
    out=text;env->ReleaseStringUTFChars(value,text);return true;
}
// The whole of a guest file, up to the original's 64 MiB.
bool read_file(const std::string& path,size_t limit,std::string& out) {
    out.clear();
    if(adr_proc::text(path,&out)){if(out.size()>limit)out.resize(limit);return true;}
    constexpr int64_t kOpenat=257,kRead=0,kClose=3,kAtFdcwd=-100,kReadOnlyCloexec=02000000;
    const int64_t fd=adr_bionic::host_syscall(kOpenat,kAtFdcwd,reinterpret_cast<int64_t>(path.c_str()),kReadOnlyCloexec,0,0,0);
    if(fd<0)return false;
    char buffer[4096];int64_t got=0;
    while(out.size()<limit && (got=adr_bionic::host_syscall(kRead,fd,reinterpret_cast<int64_t>(buffer),static_cast<int64_t>(std::min(sizeof buffer,limit-out.size())),0,0,0))>0)
        out.append(buffer,static_cast<size_t>(got));
    adr_bionic::host_syscall(kClose,fd,0,0,0,0,0);
    return got>=0;
}

void read_proc_lines(JNIEnv* env,jclass,jstring file,jobjectArray names,jlongArray out) {
    if(!file || !names || !out){throw_new(env,"java/lang/NullPointerException",nullptr);return;}
    const jsize count=env->GetArrayLength(names);
    if(count>env->GetArrayLength(out)){throw_new(env,"java/lang/IllegalArgumentException","Array lengths differ");return;}
    std::string path,text;if(!utf8(env,file,path))return;
    std::vector<std::string> fields(static_cast<size_t>(count));
    for(jsize i=0;i<count;++i) {
        auto name=static_cast<jstring>(env->GetObjectArrayElement(names,i));
        if(!name){throw_new(env,"java/lang/NullPointerException","Element in reqFields");return;}
        if(!utf8(env,name,fields[static_cast<size_t>(i)]))return;
        env->DeleteLocalRef(name);
    }
    if(!read_file(path,4095,text))return;  // the values are left as they were
    std::vector<jlong> values(static_cast<size_t>(count));
    int found=0;const char* p=text.c_str();
    while(*p && found<count) {
        for(size_t i=0;i<fields.size();++i) {
            if(std::strncmp(p,fields[i].c_str(),fields[i].size()))continue;
            p+=fields[i].size();
            while(*p==' ' || *p=='\t')++p;
            char* end=nullptr;values[i]=*p>='0' && *p<='9'?std::strtoll(p,&end,10):0;if(end)p=end;
            ++found;break;
        }
        while(*p && *p!='\n')++p;
        if(*p)++p;
    }
    env->SetLongArrayRegion(out,0,count,values.data());
}

enum : jint {kTermMask=0xff,kCombine=0x100,kParens=0x200,kQuotes=0x400,kChar=0x800,kOutString=0x1000,kOutLong=0x2000,kOutFloat=0x4000};
// android_os_Process_parseProcLineArray: buffer has end+1 bytes, for the
// terminator the original writes behind a last field.
jboolean parse_line(JNIEnv* env,char* buffer,jint start,jint finish,jintArray format,jobjectArray strings,jlongArray longs,jfloatArray floats) {
    std::vector<jint> modes(static_cast<size_t>(env->GetArrayLength(format)));
    env->GetIntArrayRegion(format,0,static_cast<jsize>(modes.size()),modes.data());
    const jsize string_count=strings?env->GetArrayLength(strings):0,long_count=longs?env->GetArrayLength(longs):0,float_count=floats?env->GetArrayLength(floats):0;
    jint i=start;jsize out=0;
    for(jint mode:modes) {
        if(mode&kParens)++i;
        else if(mode&kQuotes){if(i<finish && buffer[i]=='"')++i;else mode&=~kQuotes;}
        const char term=static_cast<char>(mode&kTermMask);const jint from=i;
        if(i>=finish)return JNI_FALSE;
        jint end=-1;
        if(mode&(kParens|kQuotes)) {
            const char close=mode&kParens?')':'"';
            while(i<finish && buffer[i]!=close)++i;
            end=i++;
        }
        while(i<finish && buffer[i]!=term)++i;
        if(end<0)end=i;
        if(i<finish){++i;if(mode&kCombine)while(i<finish && buffer[i]==term)++i;}
        if(!(mode&(kOutFloat|kOutLong|kOutString)))continue;
        const char kept=buffer[end];buffer[end]=0;
        if((mode&kOutFloat) && out<float_count){const jfloat value=std::strtof(buffer+from,nullptr);env->SetFloatArrayRegion(floats,out,1,&value);}
        if((mode&kOutLong) && out<long_count){const jlong value=mode&kChar?buffer[from]:std::strtoll(buffer+from,nullptr,10);env->SetLongArrayRegion(longs,out,1,&value);}
        if((mode&kOutString) && out<string_count) {
            std::replace_if(buffer+from,buffer+end,[](char c){return c<0x20 || c>0x7e;},'?');
            auto text=env->NewStringUTF(buffer+from);if(!text)return JNI_FALSE;
            env->SetObjectArrayElement(strings,out,text);env->DeleteLocalRef(text);
        }
        buffer[end]=kept;++out;
        if(env->ExceptionCheck())return JNI_FALSE;
    }
    return JNI_TRUE;
}
jboolean parse_proc_line(JNIEnv* env,jclass,jbyteArray bytes,jint start,jint end,jintArray format,jobjectArray strings,jlongArray longs,jfloatArray floats) {
    if(!bytes || !format){throw_new(env,"java/lang/NullPointerException",nullptr);return JNI_FALSE;}
    const jsize length=env->GetArrayLength(bytes);
    if(start<0 || end>length){throw_new(env,"java/lang/ArrayIndexOutOfBoundsException",nullptr);return JNI_FALSE;}
    std::vector<char> buffer(static_cast<size_t>(length)+1);
    env->GetByteArrayRegion(bytes,0,length,reinterpret_cast<jbyte*>(buffer.data()));
    return parse_line(env,buffer.data(),start,end,format,strings,longs,floats);
}
jboolean read_proc_file(JNIEnv* env,jclass,jstring file,jintArray format,jobjectArray strings,jlongArray longs,jfloatArray floats) {
    if(!file || !format){throw_new(env,"java/lang/NullPointerException",nullptr);return JNI_FALSE;}
    std::string path,text;if(!utf8(env,file,path) || !read_file(path,64u<<20,text))return JNI_FALSE;
    return parse_line(env,text.data(),0,static_cast<jint>(text.size()),format,strings,longs,floats);
}

// The numbered entries of /proc (this process) or of its task directory (its
// threads), in order and filled up with -1; no other directory has any.
jintArray get_pids(JNIEnv* env,jclass,jstring file,jintArray last) {
    if(!file){throw_new(env,"java/lang/NullPointerException",nullptr);return nullptr;}
    std::string path;if(!utf8(env,file,path))return nullptr;
    while(path.size()>1 && path.back()=='/')path.pop_back();
    const std::string self="/proc/"+std::to_string(GetCurrentProcessId())+"/task";
    std::vector<jint> found;
    if(path=="/proc")found.push_back(static_cast<jint>(GetCurrentProcessId()));
    else if(path==self || path=="/proc/self/task") {
        HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);if(snapshot==INVALID_HANDLE_VALUE)return nullptr;
        THREADENTRY32 entry{};entry.dwSize=sizeof entry;
        for(BOOL more=Thread32First(snapshot,&entry);more;more=Thread32Next(snapshot,&entry))
            if(entry.th32OwnerProcessID==GetCurrentProcessId())found.push_back(static_cast<jint>(entry.th32ThreadID));
        CloseHandle(snapshot);
    } else return nullptr;
    std::sort(found.begin(),found.end());
    jsize size=last?env->GetArrayLength(last):0;
    if(static_cast<size_t>(size)<found.size()) {
        if(!size)size=10;
        while(static_cast<size_t>(size)<found.size())size*=2;
        last=env->NewIntArray(size);if(!last)return nullptr;
    }
    found.resize(static_cast<size_t>(size),-1);
    env->SetIntArrayRegion(last,0,size,found.data());return last;
}
// The processes seen (this one) whose command line's first word is one of these.
jintArray get_pids_for_commands(JNIEnv* env,jclass,jobjectArray commands) {
    if(!commands){throw_new(env,"java/lang/NullPointerException",nullptr);return nullptr;}
    std::string name;adr_proc::text("/proc/self/cmdline",&name);name.resize(std::strlen(name.c_str()));
    bool match=false;
    for(jsize i=0;i<env->GetArrayLength(commands);++i) {
        auto command=static_cast<jstring>(env->GetObjectArrayElement(commands,i));std::string text;
        if(!command){throw_new(env,"java/lang/NullPointerException","Element in commands");return nullptr;}
        if(!utf8(env,command,text))return nullptr;
        match|=text==name;env->DeleteLocalRef(command);
    }
    auto result=env->NewIntArray(match?1:0);const jint pid=static_cast<jint>(GetCurrentProcessId());
    if(result && match)env->SetIntArrayRegion(result,0,1,&pid);
    return result;
}
// Bytes, of what Debug.getPss counts (framework_services.cpp); -1 for a process that cannot be read.
jlong get_pss(JNIEnv*,jclass,jint pid) {
    PROCESS_MEMORY_COUNTERS_EX counters{};counters.cb=sizeof counters;
    if(!own(pid) || !K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),sizeof counters))return -1;
    return static_cast<jlong>(counters.PrivateUsage);
}
// VmRSS, RssFile, RssAnon, VmSwap and RssShmem of /proc/<pid>/status, in KiB.
jlongArray get_rss(JNIEnv* env,jclass,jint pid) {
    static constexpr const char* names[5]={"VmRSS:","RssFile:","RssAnon:","VmSwap:","RssShmem:"};
    jlong values[5]{};std::string status;adr_proc::text("/proc/"+std::to_string(pid)+"/status",&status);
    for(int i=0;i<5;++i){const auto at=status.find(std::string("\n")+names[i]);if(at!=std::string::npos)values[i]=std::strtoll(status.c_str()+at+1+std::strlen(names[i]),nullptr,10);}
    auto result=env->NewLongArray(5);if(result)env->SetLongArrayRegion(result,0,5,values);
    return result;
}
// The processors a process may run on and those not, as masks of 64.
jlongArray get_affinity(JNIEnv* env,jclass,jint pid) {
    DWORD_PTR process=0,system=0;
    if((pid!=0 && !own(pid)) || !GetProcessAffinityMask(GetCurrentProcess(),&process,&system)){throw_new(env,"java/lang/IllegalArgumentException","Given thread does not exist");return nullptr;}
    auto result=env->NewLongArray(1);const jlong mask=static_cast<jlong>(process);
    if(result)env->SetLongArrayRegion(result,0,1,&mask);
    return result;
}
void send_signal(JNIEnv* env,jint pid,jint signal,const std::string& message) {
    if(!own(pid)){throw_new(env,"java/util/NoSuchElementException",message.c_str());return;}
    if(signal<0 || signal>64){throw_new(env,"java/lang/IllegalArgumentException","Invalid argument");return;}
    if(signal==0 || signal==3)return;  // 0 only asks whether it is there; SIGQUIT asks ART for a thread dump
    if(signal==9 || signal==15 || signal==2)AndroDosAppEndsItself(signal);
    TerminateProcess(GetCurrentProcess(),128+static_cast<UINT>(signal));
}
void send_signal_throws(JNIEnv* env,jclass,jint pid,jint signal) {
    if(pid<=0){throw_new(env,"java/lang/IllegalArgumentException",("Invalid argument: pid("+std::to_string(pid)+")").c_str());return;}
    send_signal(env,pid,signal,"Process with pid "+std::to_string(pid)+" not found");
}
void send_thread_signal_throws(JNIEnv* env,jclass,jint group,jint tid,jint signal) {
    if(group<=0 || tid<=0){throw_new(env,"java/lang/IllegalArgumentException","Invalid argument");return;}
    send_signal(env,group,signal,"Process with tid "+std::to_string(tid)+" and tgid "+std::to_string(group)+" not found");
}
JNINativeMethod process_methods[]={
    MAKE_JNI_NATIVE_METHOD("readProcLines","(Ljava/lang/String;[Ljava/lang/String;[J)V",read_proc_lines),
    MAKE_JNI_NATIVE_METHOD("readProcFile","(Ljava/lang/String;[I[Ljava/lang/String;[J[F)Z",read_proc_file),
    MAKE_JNI_NATIVE_METHOD("parseProcLine","([BII[I[Ljava/lang/String;[J[F)Z",parse_proc_line),
    MAKE_JNI_NATIVE_METHOD("getPids","(Ljava/lang/String;[I)[I",get_pids),
    MAKE_JNI_NATIVE_METHOD("getPidsForCommands","([Ljava/lang/String;)[I",get_pids_for_commands),
    MAKE_JNI_NATIVE_METHOD("getPss","(I)J",get_pss),
    MAKE_JNI_NATIVE_METHOD("getRss","(I)[J",get_rss),
    MAKE_JNI_NATIVE_METHOD("getSchedAffinity","(I)[J",get_affinity),
    MAKE_JNI_NATIVE_METHOD("sendSignalThrows","(II)V",send_signal_throws),
    MAKE_JNI_NATIVE_METHOD("sendTgSignalThrows","(III)V",send_thread_signal_throws),
    // setuid, setgid and process groups are the system's: an app gets EPERM.
    ADR_ANSWER("setUid","(I)I",1),
    ADR_ANSWER("setGid","(I)I",1),
};
// Debug's figures of the kernel's shared graphics memory: none can be read.
JNINativeMethod debug_methods[]={
    ADR_ANSWER("getDmabufHeapTotalExportedKb","()J",-1),
    ADR_ANSWER("getIonHeapsSizeKb","()J",-1),
    ADR_ANSWER("getDmabufHeapPoolsSizeKb","()J",-1),
    ADR_ANSWER("getIonPoolsSizeKb","()J",-1),
    ADR_ANSWER("getKernelCmaUsageKb","()J",-1),
};
// ServiceManager.waitForService: the services here are all there from the
// start, so what is not there now is not waited for (null, as the device's
// answer for a service that does not start).
jobject wait_for_service(JNIEnv* env,jclass manager,jstring name) {
    auto check=env->GetStaticMethodID(manager,"checkService","(Ljava/lang/String;)Landroid/os/IBinder;");
    jvalue argument{};argument.l=name;return check?env->CallStaticObjectMethodA(manager,check,&argument):nullptr;
}
JNINativeMethod service_manager_methods[]={
    MAKE_JNI_NATIVE_METHOD("waitForServiceNative","(Ljava/lang/String;)Landroid/os/IBinder;",wait_for_service),
};
// The security log of a managed device: off, and empty.
JNINativeMethod security_log_methods[]={
    ADR_ANSWER("isLoggingEnabled","()Z",JNI_FALSE),
    ADR_ANSWER("writeEvent","(I[Ljava/lang/Object;)I",0),
    ADR_ANSWER("readEvents","(Ljava/util/Collection;)V",0),
    ADR_ANSWER("readEventsSince","(JLjava/util/Collection;)V",0),
    ADR_ANSWER("readPreviousEvents","(Ljava/util/Collection;)V",0),
    ADR_ANSWER("readEventsOnWrapping","(JLjava/util/Collection;)V",0),
};
// Memory tags and tagged pointers are arm64's (an app asks through its
// ApplicationInfo's and Process's levels): none.
JNINativeMethod zygote_methods[]={
    ADR_ANSWER("nativeSupportsMemoryTagging","()Z",JNI_FALSE),
    ADR_ANSWER("nativeSupportsTaggedPointers","()Z",JNI_FALSE),
    ADR_ANSWER("nativeCurrentTaggingLevel","()I",0),
};
template<size_t N> bool bind(JNIEnv* env,const char* name,const JNINativeMethod (&methods)[N]) {
    auto type=env->FindClass(name);if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,N)==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
}
bool AndroDosRegisterFrameworkProcess(JNIEnv* env) {
    return bind(env,"android/os/Process",process_methods) && bind(env,"android/os/Debug",debug_methods) &&
           bind(env,"android/os/ServiceManager",service_manager_methods) && bind(env,"android/app/admin/SecurityLog",security_log_methods) &&
           bind(env,"com/android/internal/os/Zygote",zygote_methods);
}
