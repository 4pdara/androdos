// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A4 Windows probe (art/windows/NDK-HOST.md, "Original libc.so"): the app
// ELF loader and the bionic runtime (art/windows/java/app_native.cpp,
// bionic_runtime.cpp) outside ART: loads the fixture's libfixturelibc.so over
// the original libc.so staged in .\system\lib64 (the working directory plays
// the runtime directory, ANDROID_DATA the app's data directory), calls its
// C library suite and prints the result line and the full text. CI runs it on
// Windows 2022 and 2025, under full page heap and, built with AddressSanitizer,
// once more (.github/workflows/bionic-libc-windows.yml).
// Usage: elf-libc-probe LIBRARY GUEST_DIRECTORY [SYMBOL] (default fixture_libc_text;
// fixture_sys_text runs the native-gaps suite of libfixturesys.so);
// elf-libc-probe unix-sockets GUEST_DIRECTORY checks the AF_UNIX sockets libcore's table uses
// (unix_sockets.h), without any ELF library; elf-libc-probe java-threads LIBRARY (libfixturethreads.so)
// has libc.so stop and forget threads that it did not start, as those of Java; elf-libc-probe jni LIBRARY
// (tests/arm32/jnifixture.c) is JNI for 32-bit ARM code, elf-libc-probe ndk LIBRARY (ndkfixture.c) the NDK. The java-threads one:
// has libc.so stop and forget threads that it did not start, as those of Java.
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include <jni.h>
#include "device_time_zone.hpp"
#include "app_native.h"
#include "guest_arm32.hpp"
#include "guest_environment.hpp"
#include "ndk_symbols.h"
#include "unix_sockets.h"
int jni_check(const wchar_t* path);  // tests/arm32/jni_check.cpp
int ndk_check(const wchar_t* path);  // tests/arm32/ndk_check.cpp
extern "C" int first_locks(int with_winpthreads_alone);  // first-locks.c

extern "C" void* AndroDosAppElfOpen(const wchar_t* path,char* error,size_t error_size) noexcept;
extern "C" void* AndroDosAppElfSymbol(void* handle,const char* name) noexcept;
extern "C" void AndroDosAppElfEnterThread() noexcept;
extern "C" int AndroDosAppElfAddressInfo(const void* address,char* out,size_t size) noexcept;

// What the loader and the runtime use of the rest of the VM's module: no Java message queues, no
// frames and no engine to report to here.
uint64_t AndroDosQueueAddSource(jlong,HANDLE,void (*)(JNIEnv*,void*),void*){return 0;}
jlong AndroDosQueueForCurrentThread(){return 0;}
void AndroDosPrintFrameStatsAtExit(){}
void* AndroDosActivityOfGuest(uint32_t){return nullptr;}
void* AndroDosNativeActivitySymbol(const char*){return nullptr;}
void AndroDosAppProcessExit(int){}
// ART calls the hook as a Java thread ends; here a thread that plays one calls it itself.
static void (*thread_end)()=nullptr;
namespace art::windows {void SetThreadEndHook(void (*hook)()) noexcept {thread_end=hook;}}
void AndroDosWatchNativeMethods(){}  // no ART here
namespace androdos {const char* device_time_zone(){return "UTC";}}
// The NDK's other libraries: none, but for the log.
void* AndroDosNdkSymbol(const char*) noexcept {return nullptr;}
void* AndroDosNdkLogSymbol(const char*) noexcept {return nullptr;}
int AndroDosNdkLog(int,int,const char* tag,const char* text){return std::fprintf(stderr,"%s: %s\n",tag?tag:"",text?text:"");}
void AndroDosNdkLogAbort(const char* tag,const char* text){std::fprintf(stderr,"%s: %s\n",tag?tag:"",text?text:"");std::fflush(stderr);std::abort();}
const void* AndroDosNdkLibrary(const char*) noexcept {return nullptr;}
bool AndroDosNdkIsLibrary(const void*) noexcept {return false;}
void* AndroDosNdkLibrarySymbol(const void*,const char*) noexcept {return nullptr;}
bool AndroDosNdkImportOnly(const char*) noexcept {return false;}
extern "C" JNIIMPORT jint JNICALL JNI_GetCreatedJavaVMs(JavaVM**,jsize,jsize* count){*count=0;return JNI_OK;}

// A function of the library as the host calls it: 32-bit code through its signature (guest_arm32.hpp).
static void* function_of(void* library,const char* name,const char* signature) {
    void* at=AndroDosAppElfSymbol(library,name);
    return at && adr_arm32::active()?adr_arm32::host_pointer(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(at)),signature):at;
}

// Threads that Windows started and libc.so must know: stopped by pthread_kill sixty times, then ended.
static int java_threads_check(const wchar_t* path) {
    char error[1024]="";
    void* library=AndroDosAppElfOpen(path,error,sizeof error);
    if(!library){std::fprintf(stderr,"PROBE load failed: %s\n",error);return 1;}
    using Text=const char* (__attribute__((sysv_abi))*)();using Run=void (__attribute__((sysv_abi))*)(int);
    const auto text=[&](const char* name){return reinterpret_cast<Text>(function_of(library,name,"p"));};
    static const auto run=reinterpret_cast<Run>(function_of(library,"threads_run","vi"));
    const auto prepare=text("threads_prepare"),stop=text("threads_stop"),ended=text("threads_ended"),native=text("threads_native");
    if(!run || !prepare || !stop || !ended || !native || !thread_end){std::fprintf(stderr,"PROBE java-threads: functions or the hook\n");return 1;}
    const std::string own=native();  // threads that it did start
    if(!own.empty()){std::fprintf(stderr,"PROBE java-threads, native ones: %s\n",own.c_str());return 1;}
    for(int round=0;round<5;++round) {
        std::string wrong=prepare();std::vector<HANDLE> threads;
        for(intptr_t i=0;i<6;++i)threads.push_back(CreateThread(nullptr,0,[](void* index)->DWORD{
            AndroDosAppElfEnterThread();run(static_cast<int>(reinterpret_cast<intptr_t>(index)));thread_end();return 0;},reinterpret_cast<void*>(i),0,nullptr));
        if(wrong.empty())wrong=stop();
        for(HANDLE t:threads){if(WaitForSingleObject(t,30000)!=WAIT_OBJECT_0)wrong+=" a thread did not end";CloseHandle(t);}
        if(wrong.empty())wrong=ended();
        if(!wrong.empty()){std::fprintf(stderr,"PROBE java-threads round %d: %s\n",round,wrong.c_str());return 1;}
    }
    std::fprintf(stderr,"PROBE java-threads passed\n");
    const auto rest=text("threads_rest");const std::string restless=rest?rest():"no function";
    std::fprintf(stderr,"PROBE threads-rest %s\n",restless.empty()?"passed":restless.c_str());
    const auto files=text("threads_files");const std::string times=files?files():"no function";
    std::fprintf(stderr,"PROBE file-times %s\n",times.empty()?"passed":times.c_str());
    const int failed=first_locks(0),before=first_locks(1);
    std::fprintf(stderr,"PROBE first-locks: %d failed, %d with winpthreads alone\nPROBE first-locks %s\n",failed,before,failed==0?"passed":"failed");
    return restless.empty() && times.empty() && failed==0?0:4;
}

// Java's view of the process's AF_UNIX sockets: names, blocking calls that a close ends, and
// descriptor numbers that travel with data and are closed when nobody takes them.
extern "C" const AdrUnixSockets* AndroDosArtVmUnixSockets() noexcept;
static std::atomic<int> closed_numbers{0};
static int unix_sockets_check(const std::string& directory) {
    const AdrUnixSockets* u=AndroDosArtVmUnixSockets();
    if(!u || u->version!=ADR_UNIX_SOCKETS_VERSION)return 1;
    const auto address=[](const std::string& name,uint32_t& length){  // "@name": abstract
        std::vector<char> a(110);const uint16_t family=1;std::memcpy(a.data(),&family,2);std::memcpy(a.data()+2,name.data(),name.size());
        if(name[0]=='@'){a[2]=0;length=static_cast<uint32_t>(2+name.size());}else length=static_cast<uint32_t>(3+name.size());
        return a;};
    int failed=0;
    const auto check=[&](const char* what,long long got,long long want){
        std::fprintf(stderr,"PROBE unix %s=%lld%s\n",what,got,got==want?"":" WRONG");if(got!=want)++failed;};
    const auto close_number=[](int fd){closed_numbers+=fd;};
    for(const std::string& name:{std::string("@androdos-probe"),directory+"/probe.sock"}) {
        uint32_t length;const auto a=address(name,length);
        void* server=u->create(1);void* client=u->create(1);void* accepted=nullptr;
        check("connect-nobody",u->connect(client,a.data(),length),name[0]=='@'?-111:-2);
        check("bind",u->bind(server,a.data(),length),0);check("connect-unheard",u->connect(client,a.data(),length),-111);
        check("listen",u->listen(server,4),0);
        std::thread waiting([&]{check("accept",u->accept(server,&accepted),0);});
        Sleep(50);check("connect",u->connect(client,a.data(),length),0);waiting.join();
        if(!accepted)return 1;
        uint8_t got[110];uint32_t size=sizeof got;check("peer-name",u->name(client,1,got,&size),0);check("peer-same",size==length && !std::memcmp(got,a.data(),length),1);
        const int numbers[2]={100,20};char data[8]{};int fds[4]{},count=0,flags=0;
        check("send",u->send(accepted,"abc",3,0,numbers,2,close_number),3);
        check("events",u->events(client)&0x5,0x5);check("available",u->available(client),3);
        check("receive",u->receive(client,data,sizeof data,0,fds,1,&count,&flags),3);
        check("numbers",count==1 && fds[0]==100 && (flags&8),1);check("closed",closed_numbers.exchange(0),20);
        check("send-lost",u->send(client,"x",1,0,numbers,1,close_number),1);
        std::thread reading([&]{char b[4];check("read-closed",u->receive(accepted,b,1,0,nullptr,0,nullptr,nullptr),1);
            check("read-ended",u->receive(accepted,b,1,0,nullptr,0,nullptr,nullptr),0);});
        Sleep(50);u->hang_up(accepted);reading.join();
        check("send-to-closed",u->send(client,"y",1,0,numbers,1,close_number),-32);check("closed-again",closed_numbers.exchange(0),200);
        std::thread listening([&]{void* none=nullptr;check("accept-closed",u->accept(server,&none),-22);});
        Sleep(50);u->hang_up(server);listening.join();
        for(void* s:{server,client,accepted})u->release(s);
    }
    void* pair[2]{};check("pair",u->pair(5,pair),0);check("send-one",u->send(pair[0],"one",3,0,nullptr,0,nullptr),3);
    check("send-two",u->send(pair[0],"four",4,0,nullptr,0,nullptr),4);char b[16];
    check("message-one",u->receive(pair[1],b,sizeof b,0,nullptr,0,nullptr,nullptr),3);check("message-two",u->receive(pair[1],b,2,0,nullptr,0,nullptr,nullptr),2);
    u->set_nonblocking(pair[1],1);check("empty",u->receive(pair[1],b,1,0,nullptr,0,nullptr,nullptr),-11);
    for(void* s:pair)u->release(s);
    std::printf("RESULT %s\n",failed?"failed":"passed");return failed?3:0;
}

// A fault report (the probe has no engine around it): where, in which ELF library.
static LONG CALLBACK report_fault(EXCEPTION_POINTERS* e) {
    const DWORD code=e->ExceptionRecord->ExceptionCode;
    if(code!=EXCEPTION_ACCESS_VIOLATION && code!=EXCEPTION_ILLEGAL_INSTRUCTION && code!=EXCEPTION_PRIV_INSTRUCTION && code!=EXCEPTION_STACK_OVERFLOW &&
       code!=EXCEPTION_INT_DIVIDE_BY_ZERO && code!=EXCEPTION_BREAKPOINT)return EXCEPTION_CONTINUE_SEARCH;
    const CONTEXT* c=e->ContextRecord;char where[256]="";AndroDosAppElfAddressInfo(reinterpret_cast<void*>(c->Rip),where,sizeof where);
    std::fprintf(stderr,"PROBE fault code=0x%lx rip=0x%llx [%s] address=0x%llx tid=%lu\n",code,(unsigned long long)c->Rip,where,
        (unsigned long long)(e->ExceptionRecord->NumberParameters>1?e->ExceptionRecord->ExceptionInformation[1]:0),GetCurrentThreadId());
    std::fprintf(stderr,"PROBE regs rax=%llx rbx=%llx rcx=%llx rdx=%llx rsi=%llx rdi=%llx rbp=%llx rsp=%llx r8=%llx r9=%llx r10=%llx r11=%llx r12=%llx r13=%llx r14=%llx r15=%llx\n",
        (unsigned long long)c->Rax,(unsigned long long)c->Rbx,(unsigned long long)c->Rcx,(unsigned long long)c->Rdx,(unsigned long long)c->Rsi,(unsigned long long)c->Rdi,
        (unsigned long long)c->Rbp,(unsigned long long)c->Rsp,(unsigned long long)c->R8,(unsigned long long)c->R9,(unsigned long long)c->R10,(unsigned long long)c->R11,
        (unsigned long long)c->R12,(unsigned long long)c->R13,(unsigned long long)c->R14,(unsigned long long)c->R15);
    // The return addresses on the stack that point into ELF code: a rough backtrace.
    const auto* sp=reinterpret_cast<const unsigned long long*>(c->Rsp);
    for(int i=0,shown=0;i<2048 && shown<24;++i){MEMORY_BASIC_INFORMATION m{};if(!VirtualQuery(sp+i,&m,sizeof m) || m.State!=MEM_COMMIT || (m.Protect&(PAGE_NOACCESS|PAGE_GUARD)))break;
        char w[256]="";if(AndroDosAppElfAddressInfo(reinterpret_cast<void*>(sp[i]),w,sizeof w)){std::fprintf(stderr,"PROBE stack[%d] %s\n",i,w);++shown;}}
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}

int wmain(int argc,wchar_t** argv) {
    if(argc!=3 && argc!=4){std::fprintf(stderr,"usage: elf-libc-probe LIBRARY GUEST_DIRECTORY [SYMBOL]\n");return 2;}
    AddVectoredExceptionHandler(0,&report_fault);
    if(!std::wcscmp(argv[1],L"unix-sockets")) {
        char directory[1024];
        return WideCharToMultiByte(CP_UTF8,0,argv[2],-1,directory,sizeof directory,nullptr,nullptr)?unix_sockets_check(directory):1;
    }
    if(!std::wcscmp(argv[1],L"jni"))return jni_check(argv[2]);
    if(!std::wcscmp(argv[1],L"ndk"))return ndk_check(argv[2]);
    if(!std::wcscmp(argv[1],L"java-threads"))return java_threads_check(argv[2]);
    if(!std::wcscmp(argv[1],L"load")) {  // an app's library with all it needs, and their initializers
        LoadLibraryW(L"AndroDosFrameworkResources.dll");char why[1024]="";
        const bool loaded=AndroDosAppElfOpen(argv[2],why,sizeof why)!=nullptr;std::fprintf(stderr,"PROBE load %s%s\n",loaded?"passed":"failed: ",why);
        return loaded?0:1;
    }
    char error[1024]="";
    void* library=AndroDosAppElfOpen(argv[1],error,sizeof error);
    if(!library){std::fprintf(stderr,"PROBE load failed: %s\n",error);return 1;}
    using Suite=char* (__attribute__((sysv_abi))*)(const char*,char**);
    char symbol[128]="fixture_libc_text";
    if(argc==4 && !WideCharToMultiByte(CP_UTF8,0,argv[3],-1,symbol,sizeof symbol,nullptr,nullptr))return 1;
    // "exit-midway:SYMBOL": the suite runs on another thread and the process exits (CRT exit,
    // static destructors) while it is still in native code, as an app closed while its
    // native work runs: the exit must be clean (status 0).
    const bool exit_midway=std::strncmp(symbol,"exit-midway:",12)==0;
    if(exit_midway)std::memmove(symbol,symbol+12,std::strlen(symbol+12)+1);
    auto suite=reinterpret_cast<Suite>(AndroDosAppElfSymbol(library,symbol));
    if(!suite){std::fprintf(stderr,"PROBE %s not found\n",symbol);return 1;}
    char directory[1024];
    if(!WideCharToMultiByte(CP_UTF8,0,argv[2],-1,directory,sizeof directory,nullptr,nullptr))return 1;
    // 32-bit code: the same calls through a typed pointer, with everything the library is given below 4 GB.
    const bool narrow=adr_arm32::active();const char* where=directory;
    if(narrow){suite=reinterpret_cast<Suite>(function_of(library,symbol,"ppp"));where=reinterpret_cast<const char*>(static_cast<uintptr_t>(adr_arm32::guest_string(directory)));}
    auto* low=narrow?static_cast<uint32_t*>(adr_arm32::low_reserve(4096,MEM_COMMIT,PAGE_READWRITE)):nullptr;
    const auto run_suite=[=](int slot,char** result){
        if(!narrow)return suite(where,result);
        char* full=suite(where,reinterpret_cast<char**>(low+slot));*result=reinterpret_cast<char*>(static_cast<uintptr_t>(low[slot]));return full;
    };
    if(exit_midway) {
        std::function<void()> m=[&]{char* result=nullptr;run_suite(0,&result);};
        HANDLE t=CreateThread(nullptr,0,[](void* p)->DWORD{AndroDosAppElfEnterThread();(*static_cast<std::function<void()>*>(p))();return 0;},&m,0,nullptr);
        if(!t)return 1;
        Sleep(3000);
        std::fprintf(stderr,"PROBE exit midway\n");std::fflush(stderr);
        std::exit(0);
    }
    // A second thread runs it as well, as a Java thread would (attached on entry).
    struct Run {std::function<char*(char**)> suite;char* result=nullptr;char* full=nullptr;} second{[&](char** r){return run_suite(1,r);}};
    char* result=nullptr;char* full=run_suite(0,&result);
    std::printf("RESULT %s\n%s",result?result:"(null)",full?full:"");
    std::fflush(stdout);
    // The library's own entry point from another Windows thread.
    HANDLE thread=CreateThread(nullptr,0,[](void* p)->DWORD{AndroDosAppElfEnterThread();auto* r=static_cast<Run*>(p);r->full=r->suite(&r->result);return 0;},&second,0,nullptr);
    WaitForSingleObject(thread,INFINITE);CloseHandle(thread);
    const bool same=second.result && result && std::strcmp(second.result,result)==0;
    std::fprintf(stderr,"PROBE second thread result %s%s%s\n",same?"identical":"DIFFERENT: ",same?"":(second.result?second.result:"(null)"),"");
    if(!same)return 3;
    // Java's Os.setenv and the library's setenv change one environment, as on a device (guest_environment.hpp).
    const auto text=[](const char* value){return adr_arm32::active()?reinterpret_cast<const char*>(static_cast<uintptr_t>(adr_arm32::guest_string(value))):value;};
    auto* get=reinterpret_cast<const char* (__attribute__((sysv_abi))*)(const char*)>(AndroDosAppLibcSymbol("getenv","pp"));
    auto* set=reinterpret_cast<int (__attribute__((sysv_abi))*)(const char*,const char*,int)>(AndroDosAppLibcSymbol("setenv","ippi"));
    const auto is=[](const char* value,const char* wanted){return value && !std::strcmp(value,wanted);};
    bool shared=get && set && !AndroDosArtVmGuestSetenv("ANDRODOS_FROM_JAVA","one",1) && is(get(text("ANDRODOS_FROM_JAVA")),"one") &&
        !AndroDosArtVmGuestSetenv("ANDRODOS_FROM_JAVA","two",0) && is(get(text("ANDRODOS_FROM_JAVA")),"one") &&
        !AndroDosArtVmGuestSetenv("ANDRODOS_FROM_JAVA",nullptr,0) && !get(text("ANDRODOS_FROM_JAVA"));
    shared=shared && !set(text("ANDRODOS_FROM_NATIVE"),text("three"),1) && is(AndroDosArtVmGuestGetenv("ANDRODOS_FROM_NATIVE"),"three") && is(AndroDosArtVmGuestGetenv("ANDROID_ROOT"),"/system") &&
        !AndroDosArtVmGuestGetenv("ANDRODOS_FROM_JAVA");
    std::fprintf(stderr,"PROBE environment %s\n",shared?"shared":"NOT SHARED");
    if(!shared)return 4;
    // realpath compares the file's number before and after, in 32 bits for a 32-bit app.
    auto* real=reinterpret_cast<char* (__attribute__((sysv_abi))*)(const char*,char*)>(AndroDosAppLibcSymbol("realpath","ppp"));
    const char* found=real?real(text("/data"),nullptr):nullptr;
    std::fprintf(stderr,"PROBE realpath %s\n",found?found:"NOTHING");
    return is(found,"/data")?0:5;
}
