// SPDX-License-Identifier: Apache-2.0
// /proc for an app process: the files apps and their libraries read about
// their own process and the device. Each is made from what Windows reports at
// the moment it is opened. They name guest things only: no Windows module,
// path, account or other process appears. A mapping is named when it is one of
// the app's own libraries, or the runtime itself, which has the names it has on
// a device (libart.so, linker64); any other is listed without a name, as Linux
// lists anonymous memory.
#include "guest_proc.h"
#include "guest_arm32.hpp"
#include "guest_arm64.hpp"
#include <windows.h>
#include "app_uid.h"
#include <psapi.h>
#include <tlhelp32.h>
#include <intrin.h>
#include <algorithm>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
namespace adr_proc {
namespace {
constexpr uint64_t kPage=4096;
const unsigned kAppUid=AndroDosAppUid();  // as the libc's system call layer answers getuid
std::mutex name_lock;
std::string& process_name(){static std::string& name=*new std::string("app_process64");return name;}
void add(std::string& out,const char* format,...) __attribute__((format(printf,2,3)));
void add(std::string& out,const char* format,...) {
    char line[1024];va_list arguments;va_start(arguments,format);
    const int n=std::vsnprintf(line,sizeof line,format,arguments);va_end(arguments);
    if(n>0)out.append(line,std::min<size_t>(static_cast<size_t>(n),sizeof line-1));
}
const char* permissions(const MEMORY_BASIC_INFORMATION& m) {
    if(m.State!=MEM_COMMIT || (m.Protect&PAGE_GUARD))return "---p";
    switch(m.Protect&0xff) {
    case PAGE_READONLY:return "r--p";
    case PAGE_READWRITE:case PAGE_WRITECOPY:return "rw-p";
    case PAGE_EXECUTE:return "--xp";
    case PAGE_EXECUTE_READ:return "r-xp";
    case PAGE_EXECUTE_READWRITE:case PAGE_EXECUTE_WRITECOPY:return "rwxp";
    default:return "---p";
    }
}
// This module is the app's Java runtime and its linker: on a device that is
// libart.so, and the names in its path are how apps and their libraries tell a
// 64-bit process ("/lib64/libart.so"; packers choose their library by it).
constexpr const char* kRuntimePath="/apex/com.android.art/lib64/libart.so";
constexpr const char* kLinkerPath="/apex/com.android.runtime/bin/linker64";
void maps(std::string& out) {
    const auto known=libraries();
    MEMORY_BASIC_INFORMATION own{};VirtualQuery(reinterpret_cast<const void*>(&kPage),&own,sizeof own);
    const auto line=[&](uint64_t start,uint64_t end,const char* access,uint64_t offset,uint64_t inode,const std::string& path) {
        char head[128];const int n=std::snprintf(head,sizeof head,"%08" PRIx64 "-%08" PRIx64 " %s %08" PRIx64 " %s %" PRIu64 " ",
            start,end,access,offset,inode?"fe:00":"00:00",inode);
        out.append(head,static_cast<size_t>(n));
        if(!path.empty()){if(n<73)out.append(static_cast<size_t>(73-n),' ');out+=path;}
        out+='\n';
    };
    SYSTEM_INFO system{};GetSystemInfo(&system);
    auto* at=static_cast<const char*>(system.lpMinimumApplicationAddress);
    MEMORY_BASIC_INFORMATION m{};
    while(at<system.lpMaximumApplicationAddress && VirtualQuery(at,&m,sizeof m)==sizeof m) {
        const uint64_t start=reinterpret_cast<uint64_t>(m.BaseAddress),end=start+m.RegionSize;
        if(m.State==MEM_COMMIT) {
            const Library* library=nullptr;size_t index=0;
            for(size_t i=0;i<known.size();++i)if(start>=known[i].start && start<known[i].end){library=&known[i];index=i;break;}
            uint64_t offset=0;
            if(library)for(const auto& s:library->segments)if(start>=s.address && start<s.address+((s.size+kPage-1)&~(kPage-1)))offset=s.offset+(start-s.address);
            // ld-android.so has no file of its own on a device: the linker's functions are the linker's.
            if(library)line(start,end,permissions(m),offset,1000+index,library->path.ends_with("/ld-android.so")?kLinkerPath:library->path);
            else if(m.AllocationBase==own.AllocationBase)line(start,end,permissions(m),start-reinterpret_cast<uint64_t>(own.AllocationBase),900,kRuntimePath);
            else line(start,end,permissions(m),0,0,std::string());
        }
        at=reinterpret_cast<const char*>(end);
    }
}
struct Threads {unsigned count=1;};
Threads threads() {
    Threads result;HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    if(snapshot==INVALID_HANDLE_VALUE)return result;
    THREADENTRY32 entry{};entry.dwSize=sizeof entry;unsigned count=0;
    if(Thread32First(snapshot,&entry))do{if(entry.th32OwnerProcessID==GetCurrentProcessId())++count;}while(Thread32Next(snapshot,&entry));
    CloseHandle(snapshot);if(count)result.count=count;return result;
}
struct Usage {uint64_t resident=0,peak=0,private_bytes=0;uint64_t user=0,kernel=0,started=0;};  // bytes; 10 ms ticks (started: since boot)
Usage usage() {
    Usage u;PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof memory;
    if(K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof memory)) {
        u.resident=memory.WorkingSetSize;u.peak=memory.PeakWorkingSetSize;u.private_bytes=memory.PrivateUsage;
    }
    FILETIME created{},exited{},kernel{},user{};
    if(GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user)) {
        const auto ticks=[](const FILETIME& t){return ((static_cast<uint64_t>(t.dwHighDateTime)<<32)|t.dwLowDateTime)/100000;};
        u.user=ticks(user);u.kernel=ticks(kernel);
        FILETIME now{};GetSystemTimeAsFileTime(&now);
        const uint64_t up=GetTickCount64()/10,age=ticks(now)>ticks(created)?ticks(now)-ticks(created):0;
        u.started=up>age?up-age:0;
    }
    return u;
}
std::string command() {  // the kernel keeps 15 characters, an app process's last ones
    std::lock_guard<std::mutex> hold(name_lock);const std::string& name=process_name();
    return name.size()>15?name.substr(name.size()-15):name;
}
unsigned long processors(){const DWORD n=GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);return n?n:1;}
void status(std::string& out) {
    const DWORD pid=GetCurrentProcessId();const Usage u=usage();
    const unsigned long n=processors();const uint64_t mask=n>=64?~0ull:(1ull<<n)-1;
    add(out,"Name:\t%s\nUmask:\t0077\nState:\tR (running)\nTgid:\t%lu\nNgid:\t0\nPid:\t%lu\nPPid:\t1\nTracerPid:\t%d\n",command().c_str(),pid,pid,IsDebuggerPresent()?1:0);
    add(out,"Uid:\t%u\t%u\t%u\t%u\nGid:\t%u\t%u\t%u\t%u\nFDSize:\t256\nGroups:\t\n",kAppUid,kAppUid,kAppUid,kAppUid,kAppUid,kAppUid,kAppUid,kAppUid);
    add(out,"VmPeak:\t%8" PRIu64 " kB\nVmSize:\t%8" PRIu64 " kB\nVmLck:\t       0 kB\nVmPin:\t       0 kB\nVmHWM:\t%8" PRIu64 " kB\nVmRSS:\t%8" PRIu64 " kB\n",
        u.private_bytes/1024,u.private_bytes/1024,u.peak/1024,u.resident/1024);
    add(out,"VmData:\t%8" PRIu64 " kB\nVmSwap:\t       0 kB\nThreads:\t%u\n",u.private_bytes/1024,threads().count);
    add(out,"SigQ:\t0/0\nSigPnd:\t0000000000000000\nShdPnd:\t0000000000000000\nSigBlk:\t0000000000000000\nSigIgn:\t0000000000000000\nSigCgt:\t0000000000000000\n");
    add(out,"CapInh:\t0000000000000000\nCapPrm:\t0000000000000000\nCapEff:\t0000000000000000\nCapBnd:\t0000000000000000\nCapAmb:\t0000000000000000\n");
    add(out,"NoNewPrivs:\t0\nSeccomp:\t0\nCpus_allowed:\t%" PRIx64 "\nCpus_allowed_list:\t0-%lu\nMems_allowed:\t1\nMems_allowed_list:\t0\n",mask,n-1);
    add(out,"voluntary_ctxt_switches:\t0\nnonvoluntary_ctxt_switches:\t0\n");
}
void stat(std::string& out) {  // proc(5): 52 fields; those Windows does not count are 0
    const DWORD pid=GetCurrentProcessId();const Usage u=usage();
    add(out,"%lu (%s) R 1 0 0 0 -1 0 0 0 0 0 %" PRIu64 " %" PRIu64 " 0 0 20 0 %u 0 %" PRIu64 " %" PRIu64 " %" PRIu64 " 18446744073709551615",
        pid,command().c_str(),u.user,u.kernel,threads().count,u.started,u.private_bytes,u.resident/kPage);
    for(int field=26;field<=52;++field)out+=" 0";
    out+='\n';
}
void statm(std::string& out) {
    const Usage u=usage();add(out,"%" PRIu64 " %" PRIu64 " 0 0 0 %" PRIu64 " 0\n",u.private_bytes/kPage,u.resident/kPage,u.private_bytes/kPage);
}
void meminfo(std::string& out) {
    MEMORYSTATUSEX m{};m.dwLength=sizeof m;GlobalMemoryStatusEx(&m);
    const uint64_t swap=m.ullTotalPageFile>m.ullTotalPhys?m.ullTotalPageFile-m.ullTotalPhys:0;
    const uint64_t swap_free=m.ullAvailPageFile>m.ullAvailPhys?m.ullAvailPageFile-m.ullAvailPhys:0;
    const auto row=[&](const char* name,uint64_t bytes){add(out,"%-15s %8" PRIu64 " kB\n",name,bytes/1024);};
    row("MemTotal:",m.ullTotalPhys);row("MemFree:",m.ullAvailPhys);row("MemAvailable:",m.ullAvailPhys);
    row("Buffers:",0);row("Cached:",0);row("SwapCached:",0);row("SwapTotal:",swap);row("SwapFree:",std::min(swap,swap_free));
}
// Translated app code is told of the processor it runs on: the abilities that the kernel's side
// also gives in AT_HWCAP (art/windows/bionic/androdos_ld.cpp), as arch/arm64/kernel/cpuinfo.c
// writes them for a 64-bit and for a 32-bit process.
void arm_cpuinfo(std::string& out,const char* features) {
    const unsigned long n=processors();
    for(unsigned long i=0;i<n;++i)
        add(out,"processor\t: %lu\nBogoMIPS\t: 100.00\nFeatures\t: %s\nCPU implementer\t: 0x00\nCPU architecture: 8\nCPU variant\t: 0x0\nCPU part\t: 0x051\nCPU revision\t: 0\n\n",i,features);
}
void cpuinfo(std::string& out) {
    if(adr_arm32::active())return arm_cpuinfo(out,"half thumb fastmult vfp edsp neon vfpv3 tls vfpv4 idiva idivt vfpd32 lpae aes pmull sha2 crc32");
    if(adr_arm64::active())return arm_cpuinfo(out,"fp asimd aes pmull sha1 sha2 crc32");
    int r[4]{};__cpuid(r,0);const int last=r[0];char vendor[13]{};
    std::memcpy(vendor,&r[1],4);std::memcpy(vendor+4,&r[3],4);std::memcpy(vendor+8,&r[2],4);
    int f[4]{};__cpuid(f,1);int e[4]{};if(last>=7)__cpuidex(e,7,0);
    const unsigned base=(f[0]>>8)&15,family=base==15?base+((f[0]>>20)&255):base,model=((f[0]>>4)&15)|((base==6 || base==15)?((f[0]>>12)&0xf0):0);
    char brand[49]{};__cpuid(r,static_cast<int>(0x80000000));
    if(static_cast<unsigned>(r[0])>=0x80000004u)for(int i=0;i<3;++i){__cpuid(r,static_cast<int>(0x80000002u+static_cast<unsigned>(i)));std::memcpy(brand+16*i,r,16);}
    const char* name=brand;while(*name==' ')++name;
    struct Flag {const char* name;int word,bit;};  // 0: leaf 1 EDX, 1: leaf 1 ECX, 2: leaf 7 EBX
    static constexpr Flag kFlags[]={{"fpu",0,0},{"tsc",0,4},{"cx8",0,8},{"cmov",0,15},{"mmx",0,23},{"fxsr",0,24},{"sse",0,25},{"sse2",0,26},{"ht",0,28},
        {"pni",1,0},{"pclmulqdq",1,1},{"ssse3",1,9},{"fma",1,12},{"cx16",1,13},{"sse4_1",1,19},{"sse4_2",1,20},{"movbe",1,22},{"popcnt",1,23},
        {"aes",1,25},{"avx",1,28},{"f16c",1,29},{"rdrand",1,30},{"bmi1",2,3},{"avx2",2,5},{"bmi2",2,8},{"rdseed",2,18},{"adx",2,19},{"sha_ni",2,29}};
    std::string flags;const int words[3]={f[3],f[2],e[1]};
    for(const auto& flag:kFlags)if((words[flag.word]>>flag.bit)&1){if(!flags.empty())flags+=' ';flags+=flag.name;}
    const unsigned long n=processors();
    for(unsigned long i=0;i<n;++i)
        add(out,"processor\t: %lu\nvendor_id\t: %s\ncpu family\t: %u\nmodel\t\t: %u\nmodel name\t: %s\nstepping\t: %d\nsiblings\t: %lu\ncore id\t\t: %lu\ncpu cores\t: %lu\nflags\t\t: %s\n\n",
            i,vendor,family,model,name,f[0]&15,n,i,n,flags.c_str());
}
void uptime(std::string& out){const auto ms=GetTickCount64();add(out,"%llu.%02llu 0.00\n",ms/1000,ms%1000/10);}
}  // namespace

void set_process_name(const std::string& name){std::lock_guard<std::mutex> hold(name_lock);if(!name.empty())process_name()=name;}

bool made(const char* guest) {return !std::strncmp(guest,"/proc/",6) || !std::strncmp(guest,"/sys/devices/system/cpu/",24);}
bool text(const std::string& guest,std::string* out) {
    if(guest.compare(0,24,"/sys/devices/system/cpu/")==0) {
        // The processors as apps count them; no frequencies (cpufreq), as on a device without them.
        const std::string name=guest.substr(24);
        if(name!="present" && name!="possible" && name!="online" && name!="kernel_max")return false;
        if(out) {
            const unsigned long last=processors()-1;
            out->clear();if(name=="kernel_max")add(*out,"%lu\n",std::max(last,31ul));else if(last)add(*out,"0-%lu\n",last);else add(*out,"0\n");
        }
        return true;
    }
    if(guest.compare(0,6,"/proc/")!=0)return false;
    struct Made {const char* name;void (*make)(std::string&);};
    static constexpr Made kSystem[]={{"cpuinfo",cpuinfo},{"meminfo",meminfo},{"uptime",uptime},
        {"version",[](std::string& o){o="Linux version 6.6.0-androdos (android@localhost) #1 SMP PREEMPT\n";}}};
    static constexpr Made kProcess[]={{"maps",maps},{"status",status},{"stat",stat},{"statm",statm},
        {"comm",[](std::string& o){o=command()+"\n";}},
        {"cmdline",[](std::string& o){std::lock_guard<std::mutex> hold(name_lock);o=process_name();o+='\0';}}};
    const std::string name=guest.substr(6);
    for(const auto& file:kSystem)if(name==file.name){if(out){out->clear();file.make(*out);}return true;}
    const std::string pid=std::to_string(GetCurrentProcessId())+"/";
    const size_t at=name.compare(0,5,"self/")==0?5:name.compare(0,pid.size(),pid)==0?pid.size():std::string::npos;
    if(at==std::string::npos)return false;
    for(const auto& file:kProcess)if(name.compare(at,std::string::npos,file.name)==0){if(out){out->clear();file.make(*out);}return true;}
    return false;
}
}  // namespace adr_proc

// For libjavacore.so (owned_files.cpp), which does not link this module:
// hands the text over and answers 1, or 0 when it is none of these files.
extern "C" int AndroDosArtVmProcText(const char* guest,void (*take)(void*,const char*,size_t),void* data) {
    std::string text;if(!guest || !adr_proc::text(guest,&text))return 0;
    take(data,text.data(),text.size());return 1;
}
