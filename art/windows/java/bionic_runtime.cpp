// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A4 (art/windows/NDK-HOST.md, "Original libc.so"): the Windows side of the
// original bionic libc.so inside the app's AppContainer process.
//
//  - Thread pointer: bionic reads its TLS slots through %fs:0. The loader
//    rewrites every such access to %gs:[TEB TlsSlots[g_tp_slot]], which this
//    file keeps pointing at the thread's bionic TCB; libc.so's own 8-byte TLS
//    block (initial-exec, %fs:(reg)) lives in a second TEB slot. A vectored
//    handler restores the FS base if an access the rewrite missed faults
//    (counted and logged as ANDRODOS_BIONIC_FS_RESTORE; must stay at 0).
//  - System calls: each `syscall` in ELF code jumps to a stub that calls
//    adr_bionic_syscall_entry (System V register state, number in eax). The
//    dispatcher implements Linux calls over Windows: memory (reserve/commit),
//    files through the guest mounts (guest_system_mount.hpp) in an owned
//    descriptor table, futexes over WaitOnAddress, threads through clone on
//    Windows threads running on bionic's own stacks, time, signals as far as
//    bookkeeping and fatal signals go, getrandom. Every other number returns
//    -ENOSYS and is logged with its name (ANDRODOS_BIONIC_SYSCALL_UNIMPLEMENTED).
//  - Host: what the loader glue (art/windows/bionic/androdos_ld.cpp) asks of
//    the platform: memory for thread blocks, setting the thread pointer,
//    dlopen and friends (forwarded to the ELF loader).
#define _CRT_RAND_S
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "guest_proc.h"
#include "bionic_runtime.hpp"
#include "app_uid.h"
#include "guest_arm64.hpp"
#include "guest_arm32.hpp"
#include "guest_environment.hpp"
#include "guest_system_mount.hpp"
#include "replace_file.hpp"
#include "system_properties.hpp"
#include "unix_sockets.h"
#include "../vm/thread_stack.h"

#define SYSV __attribute__((sysv_abi))

extern "C" int64_t adr_bionic_syscall(void* frame) noexcept;
void AndroDosPrintFrameStatsAtExit();  // framework_surface.cpp
void AndroDosAppProcessExit(int status);  // framework_probe.cpp: the product run's report
extern "C" void adr_bionic_syscall_entry();
extern "C" void adr_bionic_enter_child(uint64_t child_rsp,uint64_t resume,void** save_rsp);
extern "C" [[noreturn]] void adr_bionic_switch_stack(void* rsp,void (*fn)(void*),void* arg);
#ifndef PF_RDWRFSGSBASE_AVAILABLE
#define PF_RDWRFSGSBASE_AVAILABLE 22
#endif

// The syscall entry: System V register state from a stub (red zone skipped by the stub, return
// address into the stub on the stack, number in rax, resume address in r11). Linux preserves
// every register but rax, rcx and r11: the Windows-convention dispatcher may change rdx, r8-r10
// and xmm0-5, so they are saved here (rdi, rsi, rbx, rbp, r12-15 and xmm6-15 are preserved by
// the Windows convention itself).
asm(R"(
    .text
    .globl adr_bionic_syscall_entry
    .p2align 4
adr_bionic_syscall_entry:
    pushq %rbp
    movq %rsp, %rbp
    pushq %rdi
    pushq %rsi
    pushq %rdx
    pushq %r10
    pushq %r8
    pushq %r9
    pushq %r11
    pushq %rax
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $104, %rsp
    andq $-16, %rsp
    movdqa %xmm0, 0(%rsp)
    movdqa %xmm1, 16(%rsp)
    movdqa %xmm2, 32(%rsp)
    movdqa %xmm3, 48(%rsp)
    movdqa %xmm4, 64(%rsp)
    movdqa %xmm5, 80(%rsp)
    cld
    leaq -104(%rbp), %rcx
    subq $32, %rsp
    call adr_bionic_syscall
    addq $32, %rsp
    movdqa 0(%rsp), %xmm0
    movdqa 16(%rsp), %xmm1
    movdqa 32(%rsp), %xmm2
    movdqa 48(%rsp), %xmm3
    movdqa 64(%rsp), %xmm4
    movdqa 80(%rsp), %xmm5
    movq -72(%rbp), %rbx
    movq -48(%rbp), %r9
    movq -40(%rbp), %r8
    movq -32(%rbp), %r10
    movq -24(%rbp), %rdx
    movq -16(%rbp), %rsi
    movq -8(%rbp), %rdi
    movq %rbp, %rsp
    popq %rbp
    ret

    .globl adr_bionic_enter_child
    .p2align 4
adr_bionic_enter_child:
    movq %rsp, (%r8)
    movq %rcx, %rsp
    movq %rdx, %r11
    xorl %eax, %eax
    jmp *%r11

    .globl adr_bionic_switch_stack
    .p2align 4
adr_bionic_switch_stack:
    movq %rcx, %rsp
    andq $-16, %rsp
    subq $32, %rsp
    movq %r8, %rcx
    call *%rdx
    ud2
)");

extern "C" int AndroDosAppElfAddressInfo(const void* address,char* out,size_t size) noexcept;  // app_native.cpp
namespace adr_bionic {
namespace {
// ------------------------------------------------------------------ logging
void write_line(const char* text) {
    std::string line(text);line+='\n';
    _lock_file(stderr);  // the line whole, as every other standard-error writer's (os_bootstrap.cpp)
    std::fflush(stderr);
    DWORD written=0;HANDLE err=GetStdHandle(STD_ERROR_HANDLE);
    if(err==nullptr || err==INVALID_HANDLE_VALUE || !WriteFile(err,line.data(),static_cast<DWORD>(line.size()),&written,nullptr))
        std::fputs(line.c_str(),stderr);
    _unlock_file(stderr);
}
void logf(const char* format,...) {
    char line[1024];va_list ap;va_start(ap,format);std::vsnprintf(line,sizeof line,format,ap);va_end(ap);
    write_line(line);
}
[[noreturn]] void die(const char* format,...) {
    char line[1024];va_list ap;va_start(ap,format);std::vsnprintf(line,sizeof line,format,ap);va_end(ap);
    write_line((std::string("ANDRODOS_BIONIC fatal: ")+line).c_str());TerminateProcess(GetCurrentProcess(),134);
    for(;;)Sleep(INFINITE);
}

// ------------------------------------------------------------------ Linux constants
enum : int64_t {kEPERM=1,kENOENT=2,kESRCH=3,kEINTR=4,kEIO=5,kENXIO=6,kEBADF=9,kECHILD=10,kEAGAIN=11,kENOMEM=12,kEACCES=13,kEFAULT=14,kEBUSY=16,
    kEEXIST=17,kEXDEV=18,kENOTDIR=20,kEISDIR=21,kEINVAL=22,kEMFILE=24,kENOTTY=25,kENOSPC=28,kESPIPE=29,kEROFS=30,kEPIPE=32,kERANGE=34,
    kEDOM=33,kEDEADLK=35,kENAMETOOLONG=36,kENOLCK=37,kENOSYS=38,kENOTEMPTY=39,kEOVERFLOW=75,kENOTSOCK=88,kEDESTADDRREQ=89,kEMSGSIZE=90,kEPROTOTYPE=91,
    kENOPROTOOPT=92,kEPROTONOSUPPORT=93,kESOCKTNOSUPPORT=94,kEOPNOTSUPP=95,kEAFNOSUPPORT=97,kEADDRINUSE=98,kEADDRNOTAVAIL=99,kENETDOWN=100,
    kENETUNREACH=101,kENETRESET=102,kECONNABORTED=103,kECONNRESET=104,kENOBUFS=105,kEISCONN=106,kENOTCONN=107,kESHUTDOWN=108,kETIMEDOUT=110,
    kECONNREFUSED=111,kEHOSTDOWN=112,kEHOSTUNREACH=113,kEALREADY=114,kEINPROGRESS=115,kENODATA=61,kENODEV=19,kEFBIG=27};
int64_t linux_error(DWORD error) {
    switch(error) {
    case ERROR_FILE_NOT_FOUND:case ERROR_PATH_NOT_FOUND:case ERROR_INVALID_DRIVE:case ERROR_BAD_NETPATH:case ERROR_BAD_PATHNAME:return kENOENT;
    case ERROR_ACCESS_DENIED:case ERROR_SHARING_VIOLATION:case ERROR_LOCK_VIOLATION:case ERROR_PRIVILEGE_NOT_HELD:return kEACCES;
    case ERROR_FILE_EXISTS:case ERROR_ALREADY_EXISTS:return kEEXIST;
    case ERROR_INVALID_HANDLE:return kEBADF;
    case ERROR_NOT_ENOUGH_MEMORY:case ERROR_OUTOFMEMORY:case ERROR_COMMITMENT_LIMIT:return kENOMEM;
    case ERROR_DISK_FULL:case ERROR_HANDLE_DISK_FULL:return kENOSPC;
    case ERROR_DIRECTORY:return kENOTDIR;
    case ERROR_DIR_NOT_EMPTY:return kENOTEMPTY;
    case ERROR_FILENAME_EXCED_RANGE:return kENAMETOOLONG;
    case ERROR_BROKEN_PIPE:case ERROR_NO_DATA:return kEPIPE;
    case ERROR_WRITE_PROTECT:return kEROFS;
    case ERROR_NOT_SAME_DEVICE:return kEXDEV;
    case ERROR_INVALID_NAME:case ERROR_INVALID_PARAMETER:case ERROR_NEGATIVE_SEEK:return kEINVAL;
    default:return kEIO;
    }
}
constexpr int64_t kATFdcwd=-100;
constexpr int kPROT_READ=1,kPROT_WRITE=2,kPROT_EXEC=4;
constexpr int kMAP_SHARED=1,kMAP_FIXED=0x10,kMAP_ANONYMOUS=0x20,kMAP_FIXED_NOREPLACE=0x100000;
constexpr int kO_ACCMODE=3,kO_WRONLY=1,kO_RDWR=2,kO_CREAT=0x40,kO_EXCL=0x80,kO_TRUNC=0x200,kO_APPEND=0x400,kO_NONBLOCK=0x800,
    kO_DIRECTORY=0x10000,kO_CLOEXEC=0x80000,kO_PATH=0x200000;
constexpr uint64_t kPage=4096;

// The names of the system calls libc.so uses (bionic SYSCALLS.TXT for x86_64), for the log.
struct SyscallName {int number;const char* name;};
constexpr SyscallName kNames[]={{0,"read"},{1,"write"},{3,"close"},{5,"fstat"},{7,"poll"},{8,"lseek"},{9,"mmap"},{10,"mprotect"},{11,"munmap"},
 {12,"brk"},{13,"rt_sigaction"},{14,"rt_sigprocmask"},{15,"rt_sigreturn"},{16,"ioctl"},{17,"pread64"},{18,"pwrite64"},{19,"readv"},{20,"writev"},
 {24,"sched_yield"},{25,"mremap"},{26,"msync"},{27,"mincore"},{28,"madvise"},{29,"shmget"},{30,"shmat"},{31,"shmctl"},{32,"dup"},{35,"nanosleep"},
 {36,"getitimer"},{38,"setitimer"},{39,"getpid"},{40,"sendfile"},{41,"socket"},{42,"connect"},{44,"sendto"},{45,"recvfrom"},{46,"sendmsg"},
 {47,"recvmsg"},{48,"shutdown"},{49,"bind"},{50,"listen"},{51,"getsockname"},{52,"getpeername"},{53,"socketpair"},{54,"setsockopt"},
 {55,"getsockopt"},{56,"clone"},{58,"vfork"},{59,"execve"},{60,"exit"},{61,"wait4"},{62,"kill"},{63,"uname"},{64,"semget"},{66,"semctl"},
 {67,"shmdt"},{68,"msgget"},{69,"msgsnd"},{70,"msgrcv"},{71,"msgctl"},{72,"fcntl"},{73,"flock"},{74,"fsync"},{75,"fdatasync"},{76,"truncate"},
 {77,"ftruncate"},{79,"getcwd"},{80,"chdir"},{81,"fchdir"},{91,"fchmod"},{93,"fchown"},{95,"umask"},{96,"gettimeofday"},{97,"getrlimit"},
 {98,"getrusage"},{99,"sysinfo"},{100,"times"},{101,"ptrace"},{102,"getuid"},{103,"syslog"},{104,"getgid"},{105,"setuid"},{106,"setgid"},
 {107,"geteuid"},{108,"getegid"},{109,"setpgid"},{110,"getppid"},{112,"setsid"},{113,"setreuid"},{114,"setregid"},{115,"getgroups"},
 {116,"setgroups"},{117,"setresuid"},{118,"getresuid"},{119,"setresgid"},{120,"getresgid"},{121,"getpgid"},{122,"setfsuid"},{123,"setfsgid"},
 {124,"getsid"},{125,"capget"},{126,"capset"},{127,"rt_sigpending"},{128,"rt_sigtimedwait"},{129,"rt_sigqueueinfo"},{130,"rt_sigsuspend"},
 {131,"sigaltstack"},{135,"personality"},{137,"statfs"},{138,"fstatfs"},{140,"getpriority"},{141,"setpriority"},{142,"sched_setparam"},
 {143,"sched_getparam"},{144,"sched_setscheduler"},{145,"sched_getscheduler"},{146,"sched_get_priority_max"},{147,"sched_get_priority_min"},
 {148,"sched_rr_get_interval"},{149,"mlock"},{150,"munlock"},{151,"mlockall"},{152,"munlockall"},{157,"prctl"},{158,"arch_prctl"},
 {159,"adjtimex"},{160,"setrlimit"},{161,"chroot"},{162,"sync"},{163,"acct"},{164,"settimeofday"},{165,"mount"},{166,"umount2"},{167,"swapon"},
 {168,"swapoff"},{169,"reboot"},{170,"sethostname"},{171,"setdomainname"},{175,"init_module"},{176,"delete_module"},{179,"quotactl"},
 {186,"gettid"},{187,"readahead"},{188,"setxattr"},{189,"lsetxattr"},{190,"fsetxattr"},{191,"getxattr"},{192,"lgetxattr"},{193,"fgetxattr"},
 {194,"listxattr"},{195,"llistxattr"},{196,"flistxattr"},{197,"removexattr"},{198,"lremovexattr"},{199,"fremovexattr"},{200,"tkill"},
 {202,"futex"},{203,"sched_setaffinity"},{204,"sched_getaffinity"},{217,"getdents64"},{218,"set_tid_address"},{220,"semtimedop"},
 {221,"fadvise64"},{222,"timer_create"},{223,"timer_settime"},{224,"timer_gettime"},{225,"timer_getoverrun"},{226,"timer_delete"},
 {227,"clock_settime"},{228,"clock_gettime"},{229,"clock_getres"},{230,"clock_nanosleep"},{231,"exit_group"},{233,"epoll_ctl"},{234,"tgkill"},
 {247,"waitid"},{254,"inotify_add_watch"},{255,"inotify_rm_watch"},{257,"openat"},{258,"mkdirat"},{259,"mknodat"},{260,"fchownat"},
 {262,"newfstatat"},{263,"unlinkat"},{265,"linkat"},{266,"symlinkat"},{267,"readlinkat"},{268,"fchmodat"},{269,"faccessat"},{270,"pselect6"},
 {271,"ppoll"},{272,"unshare"},{273,"set_robust_list"},{275,"splice"},{276,"tee"},{277,"sync_file_range"},{278,"vmsplice"},{280,"utimensat"},
 {281,"epoll_pwait"},{283,"timerfd_create"},{285,"fallocate"},{286,"timerfd_settime"},{287,"timerfd_gettime"},{288,"accept4"},{289,"signalfd4"},
 {290,"eventfd2"},{291,"epoll_create1"},{292,"dup3"},{293,"pipe2"},{294,"inotify_init1"},{295,"preadv"},{296,"pwritev"},
 {297,"rt_tgsigqueueinfo"},{299,"recvmmsg"},{302,"prlimit64"},{305,"clock_adjtime"},{306,"syncfs"},{307,"sendmmsg"},{308,"setns"},
 {309,"getcpu"},{310,"process_vm_readv"},{311,"process_vm_writev"},{314,"sched_setattr"},{315,"sched_getattr"},{316,"renameat2"},
 {318,"getrandom"},{319,"memfd_create"},{321,"bpf"},{324,"membarrier"},{325,"mlock2"},{326,"copy_file_range"},{327,"preadv2"},{328,"pwritev2"},
 {332,"statx"},{424,"pidfd_send_signal"},{434,"pidfd_open"},{435,"clone3"},{436,"close_range"},{438,"pidfd_getfd"},{439,"faccessat2"},
 {440,"process_madvise"},{441,"epoll_pwait2"},{462,"mseal"}};
const char* syscall_name(int64_t n) {
    for(const auto& e:kNames)if(e.number==n)return e.name;
    return "unknown";
}
std::atomic<uint32_t> g_unimplemented_counts[512];
int64_t unimplemented(int64_t n,const char* detail=nullptr) {
    const uint32_t count=(n>=0 && n<512)?++g_unimplemented_counts[n]:1;
    if(count<=8 || count%1000==0)
        logf("ANDRODOS_BIONIC_SYSCALL_UNIMPLEMENTED nr=%lld name=%s%s%s count=%u result=-ENOSYS",n,syscall_name(n),detail?" ":"",detail?detail:"",count);
    return -kENOSYS;
}
// An implemented call given an option it does not support: answered as a kernel without that
// option would, and logged (never a silent success).
std::atomic<uint32_t> g_option_counts[512];
int64_t unsupported_option(int64_t n,const char* what,int64_t value,int64_t result) {
    const uint32_t count=(n>=0 && n<512)?++g_option_counts[n]:1;
    if(count<=3 || count%10000==0)logf("ANDRODOS_BIONIC_SYSCALL_OPTION nr=%lld name=%s %s=%lld result=%lld",n,syscall_name(n),what,value,result);
    return result;
}

// ------------------------------------------------------------------ process state
DWORD g_tp_slot=TLS_OUT_OF_INDEXES,g_tls_slot=TLS_OUT_OF_INDEXES;
std::atomic<bool> g_initialized{false};
uint64_t g_tls_image=0;bool g_has_tls=false;
using GlueAttach=void* (SYSV*)(uintptr_t,uintptr_t);
GlueAttach g_attach=nullptr;
std::atomic<uint64_t> g_end_attached{0};
LoaderHooks g_hooks{};
std::atomic<uint64_t> g_restores{0};
// Executable ranges of rewritten ELF code, append-only and read without a lock (the safety net
// runs inside a vectored exception handler, for every access violation of the process).
constexpr size_t kMaxCode=1024;std::atomic<uintptr_t> g_code_start[kMaxCode],g_code_end[kMaxCode];std::atomic<size_t> g_code_count{0};
std::mutex g_code_lock;
const uint32_t kAppUid=AndroDosAppUid();  // app_uid.h
std::atomic<uint32_t> g_umask{077};

uint32_t teb_offset(DWORD slot){return 0x1480+8*slot;}  // TEB.TlsSlots (64 entries) on x64
void set_thread_pointer(void* tp){TlsSetValue(g_tp_slot,tp);}
void* thread_pointer(){return TlsGetValue(g_tp_slot);}
void init_thread_tls_slot(){if(g_has_tls)TlsSetValue(g_tls_slot,reinterpret_cast<void*>(g_tls_image));}

// ------------------------------------------------------------------ the safety net
// An %fs access the rewrite missed faults at a low address (Windows resets the FS base to 0 on
// every context switch). In rewritten ELF code, the handler sets the FS base to the thread's
// bionic thread pointer and retries; every restore is counted and logged: tests require none.
bool in_code(uintptr_t pc) {
    const size_t n=g_code_count.load(std::memory_order_acquire);
    for(size_t i=0;i<n;++i)if(pc>=g_code_start[i].load(std::memory_order_relaxed) && pc<g_code_end[i].load(std::memory_order_relaxed))return true;
    return false;
}
LONG CALLBACK fs_safety_net(EXCEPTION_POINTERS* info) {
    if(info->ExceptionRecord->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION)return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t pc=info->ContextRecord->Rip;
    if(!in_code(pc))return EXCEPTION_CONTINUE_SEARCH;
    // A %fs segment override among the instruction's prefixes.
    const auto* code=reinterpret_cast<const uint8_t*>(pc);bool fs=false;
    for(int i=0;i<15;++i){const uint8_t b=code[i];if(b==0x64){fs=true;break;}
        if(!(b==0x66 || b==0x67 || b==0xf0 || b==0xf2 || b==0xf3 || b==0x2e || b==0x36 || b==0x3e || b==0x26 || b==0x65 || (b&0xf0)==0x40))break;}
    void* tp=thread_pointer();
    if(!fs || !tp || !IsProcessorFeaturePresent(PF_RDWRFSGSBASE_AVAILABLE))return EXCEPTION_CONTINUE_SEARCH;
    asm volatile("wrfsbase %0"::"r"(reinterpret_cast<uint64_t>(tp)));
    const uint64_t n=++g_restores;
    if(n<=64)logf("ANDRODOS_BIONIC_FS_RESTORE count=%llu rip=%p",static_cast<uint64_t>(n),reinterpret_cast<void*>(pc));
    return EXCEPTION_CONTINUE_EXECUTION;
}

// ------------------------------------------------------------------ Code that a library writes itself
// A packed library makes its executable pages writable, decrypts its code there and runs it. The
// loader rewrote those pages (system calls, %fs) before it ran, so:
//   - mprotect to writable gives the original bytes back first;
//   - mprotect to executable rewrites what is there now, so that no system call of it reaches the
//     NT kernel;
//   - writable and executable at once is never both: the pages are writable until something runs
//     there, then rewritten and executable until something writes there. A page that its own code
//     writes to, or that goes back and forth, stays both, with the rewrites it has.
// Pages that a library never makes writable are not in g_own_pages and cost nothing.
struct CodeImage {uintptr_t start,end;void* library;};
enum class OwnPage : uint8_t {written,  // writable: the original bytes, or the library's own
    waiting,   // asked for as writable and executable: writable now
    running,   // the same: executable now
    both};     // the same, given up: writable and executable
struct OwnState {OwnPage page;uint8_t turns;};
CodeHooks g_code_hooks{};std::recursive_mutex g_own_lock;std::vector<CodeImage> g_images;std::map<uintptr_t,OwnState> g_own_pages;
std::atomic<bool> g_own_any{false};
std::map<uintptr_t,uintptr_t>& g_libraries=*new std::map<uintptr_t,uintptr_t>;  // the images of loaded libraries: start, end
constexpr uint8_t kMaxTurns=16;
const CodeImage* image_of(uintptr_t address) {
    for(const auto& i:g_images)if(address>=i.start && address<i.end)return &i;
    return nullptr;
}
DWORD protection(int prot);
bool set_pages(uintptr_t from,uintptr_t to,DWORD protect){DWORD old;return VirtualProtect(reinterpret_cast<void*>(from),to-from,protect,&old)!=0;}
// The part of an mprotect that lies in one library's executable segments.
int64_t protect_own_code(const CodeImage& image,uintptr_t from,uintptr_t to,int prot) {
    const bool write=prot&kPROT_WRITE,execute=prot&kPROT_EXEC;
    bool changed=false;for(uintptr_t at=from;at<to && !changed;at+=kPage)changed=g_own_pages.count(at)!=0;
    if(write) {
        if(!set_pages(from,to,PAGE_READWRITE))return -kENOMEM;
        g_code_hooks.release(image.library,from,to);
        for(uintptr_t at=from;at<to;at+=kPage) {
            auto& state=g_own_pages.try_emplace(at,OwnState{OwnPage::written,0}).first->second;
            state.page=execute?OwnPage::waiting:OwnPage::written;
        }
        g_own_any=true;return 0;
    }
    if(execute && changed) {
        if(!set_pages(from,to,PAGE_READWRITE))return -kENOMEM;
        g_code_hooks.release(image.library,from,to);  // rewrites that running pages still have
        if(!g_code_hooks.claim(image.library,from,to))return -kENOMEM;
        for(uintptr_t at=from;at<to;at+=kPage)g_own_pages.erase(at);
        FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(from),to-from);
    }
    // Neither: a write there is the library's own fault again, and code there is rewritten before it runs.
    if(!execute)for(uintptr_t at=from;at<to;at+=kPage)if(auto it=g_own_pages.find(at);it!=g_own_pages.end())it->second.page=OwnPage::written;
    return set_pages(from,to,protection(prot))?0:-kENOMEM;
}
// An access that the state of such a page does not allow yet.
LONG own_code_fault(EXCEPTION_POINTERS* info) {
    const auto* record=info->ExceptionRecord;
    if(!g_own_any.load(std::memory_order_acquire) || record->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION || record->NumberParameters<2)return EXCEPTION_CONTINUE_SEARCH;
    const ULONG_PTR kind=record->ExceptionInformation[0];const uintptr_t page=record->ExceptionInformation[1]&~(static_cast<uintptr_t>(kPage)-1);
    if(kind!=1 && kind!=8)return EXCEPTION_CONTINUE_SEARCH;
    std::lock_guard<std::recursive_mutex> guard(g_own_lock);
    auto it=g_own_pages.find(page);if(it==g_own_pages.end())return EXCEPTION_CONTINUE_SEARCH;
    const CodeImage* image=image_of(page);if(!image)return EXCEPTION_CONTINUE_SEARCH;
    OwnState& state=it->second;
    if(kind==8) {
        if(state.page==OwnPage::running || state.page==OwnPage::both)return EXCEPTION_CONTINUE_EXECUTION;  // another thread was first
        if(state.page!=OwnPage::waiting)return EXCEPTION_CONTINUE_SEARCH;
        // The waiting pages around it, so that no instruction is cut at a page's end.
        uintptr_t from=page,to=page+kPage;
        for(auto f=g_own_pages.find(from-kPage);f!=g_own_pages.end() && f->second.page==OwnPage::waiting && from>image->start;f=g_own_pages.find(from-kPage))from-=kPage;
        for(auto f=g_own_pages.find(to);f!=g_own_pages.end() && f->second.page==OwnPage::waiting && to<image->end;f=g_own_pages.find(to))to+=kPage;
        if(!g_code_hooks.claim(image->library,from,to))return EXCEPTION_CONTINUE_SEARCH;
        for(uintptr_t at=from;at<to;at+=kPage){auto& each=g_own_pages.find(at)->second;each.page=OwnPage::running;}
        if(!set_pages(from,to,PAGE_EXECUTE_READ))return EXCEPTION_CONTINUE_SEARCH;
        FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(from),to-from);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if(state.page==OwnPage::written)return EXCEPTION_CONTINUE_SEARCH;
    if(state.page==OwnPage::waiting || state.page==OwnPage::both)
        return set_pages(page,page+kPage,state.page==OwnPage::both?PAGE_EXECUTE_READWRITE:PAGE_READWRITE)?EXCEPTION_CONTINUE_EXECUTION:EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t pc=info->ContextRecord->Rip;
    if((pc>=page-15 && pc<page+kPage) || ++state.turns>=kMaxTurns) {
        state.page=OwnPage::both;return set_pages(page,page+kPage,PAGE_EXECUTE_READWRITE)?EXCEPTION_CONTINUE_EXECUTION:EXCEPTION_CONTINUE_SEARCH;
    }
    if(!set_pages(page,page+kPage,PAGE_READWRITE))return EXCEPTION_CONTINUE_SEARCH;
    g_code_hooks.release(image->library,page,page+kPage);state.page=OwnPage::waiting;
    return EXCEPTION_CONTINUE_EXECUTION;
}

// ------------------------------------------------------------------ clone children
struct ThreadRecord {
    void* windows_rsp=nullptr;ULONG_PTR stack_base=0,stack_limit=0,deallocation_stack=0;
    int* clear_tid=nullptr;uintptr_t deferred_unmap=0;size_t deferred_size=0;int exit_status=0;
};
thread_local ThreadRecord* t_record=nullptr;
// Signal state (bookkeeping; see the signal calls below).
struct KernelSigaction {uint64_t handler,flags,restorer,mask;};
std::mutex g_signal_lock;KernelSigaction g_actions[65]{};
thread_local uint64_t t_sigmask=0;
struct LinuxStackT {uint64_t sp;int32_t flags;int32_t pad;uint64_t size;};
thread_local LinuxStackT t_altstack{0,2,0,0};  // SS_DISABLE
thread_local char t_name[16]="";

// ------------------------------------------------------------------ memory
// Every anonymous or file mapping made through mmap: a reservation (anonymous) or a view
// (file). Pages inside a reservation are committed with the requested protection, or only
// reserved for PROT_NONE; munmap of part of a reservation decommits (Windows cannot release
// part of a reservation), of all of it releases it.
struct Region {size_t size;bool view;HANDLE section;uintptr_t view_base=0;uintptr_t beyond_eof=0,tail_reserve=0;};  // beyond_eof: first page past the file (SIGBUS)
std::mutex g_memory_lock;std::map<uintptr_t,Region>& g_regions=*new std::map<uintptr_t,Region>;
DWORD protection(int prot) {
    const bool r=prot&kPROT_READ,w=prot&kPROT_WRITE,x=prot&kPROT_EXEC;
    if(x)return w?PAGE_EXECUTE_READWRITE:(r?PAGE_EXECUTE_READ:PAGE_EXECUTE);
    if(w)return PAGE_READWRITE;
    return r?PAGE_READONLY:PAGE_NOACCESS;
}
uint64_t round_up(uint64_t v,uint64_t a){return (v+a-1)&~(a-1);}
// New memory for the app where its code can address it: top down, as Linux places mmap regions (the low
// 4 GiB stay for ART's 32-bit references), and below 4 GB for 32-bit code.
void* reserve_for_app(size_t size,DWORD type,DWORD protect) {
    return adr_arm32::active()?adr_arm32::low_reserve(size,type,protect):VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_TOP_DOWN|type,protect);
}
std::map<uintptr_t,Region>::iterator region_of(uintptr_t address) {
    auto it=g_regions.upper_bound(address);
    if(it==g_regions.begin())return g_regions.end();
    --it;return address<it->first+it->second.size?it:g_regions.end();
}
// Walks [start, end) page run by page run with VirtualQuery.
template<class F> bool each_run(uintptr_t start,uintptr_t end,F f) {
    for(uintptr_t at=start;at<end;) {
        MEMORY_BASIC_INFORMATION mbi{};
        if(!VirtualQuery(reinterpret_cast<void*>(at),&mbi,sizeof mbi))return false;
        const uintptr_t run_end=std::min<uintptr_t>(end,reinterpret_cast<uintptr_t>(mbi.BaseAddress)+mbi.RegionSize);
        if(!f(at,run_end-at,mbi))return false;
        at=run_end;
    }
    return true;
}
// Whether the app could write there itself. The kernel answers EFAULT where it could not, and Chromium
// asks just that of memory it has locked (getrlimit into a read-only page, base/memory/protected_memory_posix.cc).
// For calls that are made seldom: each look is a call to Windows.
bool app_writes(const void* address,size_t size) {
    const auto start=reinterpret_cast<uintptr_t>(address);
    return start && start+size>start && each_run(start,start+size,[](uintptr_t,size_t,const MEMORY_BASIC_INFORMATION& mbi){
        return mbi.State==MEM_COMMIT && (mbi.Protect&(PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY));});
}
// Fresh zero pages with `prot` over [start, start+size) inside one of our reservations.
bool fresh_pages(uintptr_t start,size_t size,int prot) {
    return each_run(start,start+size,[&](uintptr_t at,size_t n,const MEMORY_BASIC_INFORMATION& mbi){
        if(mbi.State==MEM_COMMIT && !VirtualFree(reinterpret_cast<void*>(at),n,MEM_DECOMMIT))return false;
        if(mbi.State==MEM_FREE)return false;
        return true;
    }) && (prot==0 || VirtualAlloc(reinterpret_cast<void*>(start),size,MEM_COMMIT,protection(prot))!=nullptr);
}

// ------------------------------------------------------------------ files
// The owned descriptor table of the app's native code: Linux numbering (the lowest free number),
// Windows handles never exposed, names resolved through the guest mounts as libcore's and the
// subset's (guest_system_mount.hpp). 0-2 are the standard streams (stdin reads end of file,
// stdout and stderr go to the process's standard error, as with the subset).
// Besides files and directories, a descriptor can be (net_io section below): one end of an
// in-process byte channel (pipe2, AF_UNIX socketpair and connections, the netd DNS proxy), a
// Winsock socket (AF_INET/AF_INET6), an eventfd counter, an epoll or inotify instance or a device
// (/dev/null, /dev/zero, /dev/urandom).
struct Channel;struct Counter;struct Epoll;struct UnixListener;struct LockOwner;struct Timer;struct Notify;
enum class Kind : uint8_t {file,channel,socket,unix_socket,counter,epoll,device,timer,notify};
struct File {
    Kind kind=Kind::file;
    HANDLE handle=INVALID_HANDLE_VALUE;bool directory=false,pipe=false;int status=0;  // O_ACCMODE|O_APPEND|O_NONBLOCK
    std::string guest;std::mutex position;
    std::vector<std::pair<std::string,uint8_t>> listing;size_t next=0;bool listed=false;
    // Channel ends (pipes, AF_UNIX stream/seqpacket/datagram pairs and connections).
    std::shared_ptr<Channel> channel;int side=0;
    // Sockets: Winsock (always non-blocking underneath; blocking is emulated) or AF_UNIX.
    SOCKET sock=INVALID_SOCKET;int family=0,type=0,protocol=0;bool bound=false,shut_wr=false,connect_pending=false;
    int64_t rcv_timeout_ns=0,snd_timeout_ns=0;int reuseaddr=0,reuseport=0;
    std::string unix_name,peer_name;std::shared_ptr<UnixListener> listener;  // listener: the bound name
    bool shut_rd=false,passcred=false;int linger[2]{};  // AF_UNIX: shutdown before a connection; SO_PASSCRED; SO_LINGER, recorded
    std::shared_ptr<Counter> counter;std::shared_ptr<Epoll> epoll;int device=0;uint64_t device_offset=0;std::string text;std::shared_ptr<Timer> timer;std::shared_ptr<Notify> notify;  // text: a /proc file's
    // Record locks: the file's identity, and this open file description's OFD locks.
    std::string lock_id;std::unique_ptr<LockOwner> ofd;
    std::atomic<int> memory{-1};  // a memory file (memfd_create, ASharedMemory): the protections a mapping may have
    std::atomic<int> seals{0};    // and what may no longer be done to it (F_ADD_SEALS)
    ~File();
};
struct Slot {std::shared_ptr<File> file;bool cloexec=false;int standard=-1;};
// F_SEAL_*. ASharedMemory's files are memory files whose size is sealed, as Android's are.
constexpr int kSealSeal=1,kSealShrink=2,kSealGrow=4,kSealWrite=8,kSealFutureWrite=16,kSealExec=32;
int seals_of(const File& f){return f.seals|((f.memory&kPROT_WRITE) || (f.seals&kSealWrite)?0:kSealFutureWrite);}
// Whether the seals of a memory file let its size become `size`.
bool may_resize(const File& f,uint64_t size) {
    if(f.memory<0 || !(f.seals&(kSealGrow|kSealShrink)))return true;
    LARGE_INTEGER now{};if(!GetFileSizeEx(f.handle,&now))return true;
    const uint64_t old=static_cast<uint64_t>(now.QuadPart);
    return !((size>old && (f.seals&kSealGrow)) || (size<old && (f.seals&kSealShrink)));
}
// Whether they let bytes up to `end` be written: that can make the file larger, never smaller.
bool may_write_to(const File& f,uint64_t end) {
    LARGE_INTEGER now{};
    return f.memory<0 || !(f.seals&kSealGrow) || !GetFileSizeEx(f.handle,&now) || end<=static_cast<uint64_t>(now.QuadPart);
}
// Process-wide state that other threads (Java daemon threads still in native code) may use while
// the process exits: never destroyed, so no static destructor runs under them (an open socket or
// channel in the table would otherwise be closed against already-destroyed state).
std::mutex g_files_lock;std::vector<Slot>& g_fds=*new std::vector<Slot>;
constexpr size_t kMaxFds=32768;
void init_fds(){if(g_fds.empty()){g_fds.resize(3);for(int i=0;i<3;++i)g_fds[i].standard=i;}}
// Java's files have their own table (owned_files.cpp), whose numbers start where this one's end.
// An app hands such a number to its native code (ParcelFileDescriptor.getFd, detachFd): it is the
// same open file there, with one position, for every call here, and close closes it for both. What
// is kept here of it goes when Java closes the number (AndroDosArtVmJavaFileClosed).
constexpr int64_t kJavaFiles=32768;
static_assert(kJavaFiles>=static_cast<int64_t>(kMaxFds));
std::mutex g_java_files_lock;std::map<int64_t,std::shared_ptr<File>>& g_java_files=*new std::map<int64_t,std::shared_ptr<File>>;
template<class F> F javacore_function(const char* name) {
    HMODULE javacore=GetModuleHandleW(L"libjavacore.so");
    return javacore?reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(javacore,name))):nullptr;
}
Slot java_slot(int64_t fd) {
    std::lock_guard<std::mutex> guard(g_java_files_lock);
    auto it=g_java_files.find(fd);
    if(it==g_java_files.end()) {
        static const auto access=javacore_function<int (*)(int32_t)>("AndroDosGuestFileAccess");
        static const auto open=javacore_function<HANDLE (*)(int32_t)>("AndroDosGuestFileHandle");
        const int may=access && open?access(static_cast<int32_t>(fd)):0;  // 1 read, 2 write, 4 append, 8 a SharedMemory
        HANDLE handle=may?open(static_cast<int32_t>(fd)):nullptr;
        if(!handle)return {};
        auto file=std::make_shared<File>();file->handle=handle;
        file->status=((may&3)==3?kO_RDWR:(may&2)?kO_WRONLY:0)|((may&4)?kO_APPEND:0);
        if(may&8){file->memory=(may&2)?7:5;file->seals=kSealShrink|kSealGrow;}
        it=g_java_files.emplace(fd,std::move(file)).first;
    }
    Slot s;s.file=it->second;s.cloexec=true;return s;
}
Slot slot_of(int64_t fd) {
    fd=static_cast<int32_t>(fd);  // a descriptor is an int to the kernel
    if(fd>=kJavaFiles)return java_slot(fd);
    std::lock_guard<std::mutex> guard(g_files_lock);init_fds();
    if(fd<0 || static_cast<size_t>(fd)>=g_fds.size())return {};
    return g_fds[fd];
}
bool valid(const Slot& s){return s.file || s.standard>=0;}
int64_t install(std::shared_ptr<File> file,bool cloexec,int64_t minimum=0) {
    std::lock_guard<std::mutex> guard(g_files_lock);init_fds();
    for(size_t i=static_cast<size_t>(minimum);i<kMaxFds;++i) {
        if(i>=g_fds.size())g_fds.resize(i+1);
        if(!valid(g_fds[i])){g_fds[i].file=std::move(file);g_fds[i].cloexec=cloexec;g_fds[i].standard=-1;return static_cast<int64_t>(i);}
    }
    return -kEMFILE;
}
// A received descriptor (SCM_RIGHTS): another number of the same open file, or a standard stream.
int64_t install_slot(const Slot& s,bool cloexec) {
    std::lock_guard<std::mutex> guard(g_files_lock);init_fds();
    for(size_t i=0;i<kMaxFds;++i) {
        if(i>=g_fds.size())g_fds.resize(i+1);
        if(!valid(g_fds[i])){g_fds[i]=s;g_fds[i].cloexec=cloexec;return static_cast<int64_t>(i);}
    }
    return -kEMFILE;
}
// The working directory of the app's native code: "/" as in an app process, or what chdir set.
// Java's own is the property user.dir, which stays "/" on Android too.
std::mutex g_cwd_lock;
std::string g_cwd;  // empty: "/"
std::string working_directory(){std::lock_guard<std::mutex> guard(g_cwd_lock);return g_cwd;}
// "/a/b/../c/./d" as "/a/c/d": what getcwd returns.
std::string normal_path(const std::string& path) {
    std::vector<std::string> parts;
    for(size_t at=0;at<path.size();) {
        const size_t end=std::min(path.find('/',at),path.size());const std::string part=path.substr(at,end-at);at=end+1;
        if(part.empty() || part==".")continue;
        if(part==".."){if(!parts.empty())parts.pop_back();continue;}
        parts.push_back(part);
    }
    std::string out;for(const auto& part:parts)out+="/"+part;
    return out;
}
// A guest path: absolute, relative to a directory descriptor, or relative to
// the working directory. In "/" a relative name with AT_FDCWD stays relative
// here; host_name resolves it from "/", as libcore's files and the subset's
// open() do, so native code reaches the same files as Java.
int64_t guest_name(int64_t dirfd,const char* path,std::string& guest) {
    if(!path)return -kEFAULT;
    if(!*path)return -kENOENT;
    // The kernel reads dirfd as an int: libc passes AT_FDCWD in a 32-bit
    // register, so the upper half of the 64-bit argument is zero.
    dirfd=static_cast<int32_t>(dirfd);
    if(path[0]=='/')guest=path;
    else if(dirfd==kATFdcwd){const std::string cwd=working_directory();guest=cwd.empty()?path:cwd+"/"+path;}
    else {
        Slot s=slot_of(dirfd);if(!valid(s))return -kEBADF;
        if(!s.file || !s.file->directory)return -kENOTDIR;
        guest=s.file->guest+(s.file->guest.size()>1?"/":"")+path;
    }
    return 0;
}
int64_t host_name(const std::string& guest,std::wstring& out) {
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,guest.c_str(),-1,nullptr,0);
    if(n<=0)return -kEINVAL;
    if(n>32768)return -kENAMETOOLONG;
    out.assign(static_cast<size_t>(n),L'\0');
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,guest.c_str(),-1,out.data(),n))return -kEINVAL;
    out.resize(static_cast<size_t>(n)-1);
    // No Windows namespace may be named from a guest path: UNC or device
    // prefixes (two leading separators) are refused here, as libcore's
    // adr_java::path refuses them; drive-like components are refused, and ':'
    // and the others Windows has a use for are stored as stand-ins by the guest path model
    // (guest_system_path.hpp), so none reaches Windows (no drive, no stream, no pattern).
    const auto separator=[](wchar_t c){return c==L'/' || c==L'\\';};
    if(out.size()>1 && separator(out[0]) && separator(out[1]))return -kENOENT;
    // The same guest file system as libcore's files and the subset's (/system, /data,
    // /storage/emulated/0, the rest below the runtime directory): no name, 8.3 short
    // names and ".." included, reaches another host directory.
    if(adr_system_mount::guest(out)!=ERROR_SUCCESS)return -kENOENT;
    return 0;
}
int64_t resolve(int64_t dirfd,const char* path,std::wstring& host,std::string* guest_out=nullptr) {
    std::string guest;if(int64_t r=guest_name(dirfd,path,guest))return r;
    if(guest_out)*guest_out=guest;
    return host_name(guest,host);
}
struct LinuxTimespec {int64_t sec,nsec;};
struct LinuxStat {uint64_t dev,ino,nlink;uint32_t mode,uid,gid,pad0;uint64_t rdev;int64_t size,blksize,blocks;LinuxTimespec atime,mtime,ctime;int64_t unused[3];};
static_assert(sizeof(LinuxStat)==144,"struct stat (x86_64)");
LinuxTimespec unix_time(const FILETIME& t) {
    const uint64_t v=(static_cast<uint64_t>(t.dwHighDateTime)<<32)|t.dwLowDateTime;const uint64_t unix100=v-116444736000000000ULL;
    return {static_cast<int64_t>(unix100/10000000),static_cast<int64_t>((unix100%10000000)*100)};
}
void fill_stat(const BY_HANDLE_FILE_INFORMATION& i,LinuxStat* s) {
    std::memset(s,0,sizeof *s);
    s->dev=i.dwVolumeSerialNumber;s->ino=(static_cast<uint64_t>(i.nFileIndexHigh)<<32)|i.nFileIndexLow;s->nlink=i.nNumberOfLinks;
    const bool dir=i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY,ro=i.dwFileAttributes&FILE_ATTRIBUTE_READONLY;
    s->mode=dir?(040000|0771):(0100000|(ro?0444:0660));
    s->uid=kAppUid;s->gid=kAppUid;
    s->size=dir?4096:static_cast<int64_t>((static_cast<uint64_t>(i.nFileSizeHigh)<<32)|i.nFileSizeLow);
    s->blksize=4096;s->blocks=(s->size+511)/512;
    s->atime=unix_time(i.ftLastAccessTime);s->mtime=unix_time(i.ftLastWriteTime);s->ctime=unix_time(i.ftLastWriteTime);
}
void fill_standard_stat(LinuxStat* s){std::memset(s,0,sizeof *s);s->mode=020000|0620;s->uid=kAppUid;s->gid=kAppUid;s->blksize=4096;s->nlink=1;s->rdev=0x8800;}
HANDLE open_host(const std::wstring& host,DWORD access,DWORD disposition) {
    return CreateFileW(host.c_str(),access,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,disposition,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
}

// ------------------------------------------------------------------ time
LinuxTimespec realtime() {
    FILETIME ft;GetSystemTimePreciseAsFileTime(&ft);return unix_time(ft);
}
LinuxTimespec monotonic() {
    static const int64_t frequency=[]{LARGE_INTEGER f;QueryPerformanceFrequency(&f);return f.QuadPart;}();
    LARGE_INTEGER c;QueryPerformanceCounter(&c);
    return {c.QuadPart/frequency,static_cast<int64_t>((c.QuadPart%frequency)*1000000000/frequency)};
}
LinuxTimespec cpu_time(bool thread,HANDLE which=GetCurrentThread()) {
    FILETIME a,b,k,u;
    const BOOL ok=thread?GetThreadTimes(which,&a,&b,&k,&u):GetProcessTimes(GetCurrentProcess(),&a,&b,&k,&u);
    if(!ok)return {0,0};
    const uint64_t t=((static_cast<uint64_t>(k.dwHighDateTime)<<32)|k.dwLowDateTime)+((static_cast<uint64_t>(u.dwHighDateTime)<<32)|u.dwLowDateTime);
    return {static_cast<int64_t>(t/10000000),static_cast<int64_t>((t%10000000)*100)};
}
int64_t clock_now(int64_t clock,LinuxTimespec& ts) {
    switch(clock) {
    case 0:case 5:case 11:ts=realtime();return 0;                         // REALTIME, REALTIME_COARSE, TAI
    case 1:case 4:case 6:case 7:case 8:case 9:ts=monotonic();return 0;  // MONOTONIC(_RAW/_COARSE), BOOTTIME(_ALARM), REALTIME_ALARM uses realtime
    case 2:ts=cpu_time(false);return 0;                                  // PROCESS_CPUTIME_ID
    case 3:ts=cpu_time(true);return 0;                                   // THREAD_CPUTIME_ID
    default:break;
    }
    // pthread_getcpuclockid, clock_getcpuclockid: ~id << 3, bit 2 for a thread, then which time (2: all of it).
    clock=static_cast<int32_t>(clock);if(clock>=0 || (clock&3)==3)return -kEINVAL;
    const auto id=static_cast<DWORD>(~(clock>>3));
    if(!(clock&4)){if(id && id!=GetCurrentProcessId())return -kEINVAL;ts=cpu_time(false);return 0;}
    if(!id || id==GetCurrentThreadId()){ts=cpu_time(true);return 0;}
    const HANDLE thread=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,id);
    const bool ours=thread && GetProcessIdOfThread(thread)==GetCurrentProcessId();
    if(ours)ts=cpu_time(true,thread);
    if(thread)CloseHandle(thread);
    return ours?0:-kEINVAL;
}
int64_t to_ns(const LinuxTimespec& t){return t.sec*1000000000LL+t.nsec;}
// Sleeps for `ns` nanoseconds with a high-resolution waitable timer.
void sleep_ns(int64_t ns) {
    if(ns<=0){SwitchToThread();return;}
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    if(!timer){Sleep(static_cast<DWORD>((ns+999999)/1000000));return;}
    LARGE_INTEGER due;due.QuadPart=-((ns+99)/100);
    if(SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))WaitForSingleObject(timer,INFINITE);else Sleep(static_cast<DWORD>((ns+999999)/1000000));
    CloseHandle(timer);
}
// ---- waits that a signal ends (see "signals to another thread")
struct Interrupted {};                    // leaves a system call that waits: -EINTR, or the call starts again
thread_local bool t_interruptible=false;  // inside a system call of app code
struct InterruptibleScope {bool before=t_interruptible;InterruptibleScope(){t_interruptible=true;}~InterruptibleScope(){t_interruptible=before;}};
bool signal_waiting();
void interruption_point(){if(t_interruptible && signal_waiting())throw Interrupted{};}
std::atomic<bool> g_cross_signals{false};  // the app sends signals between its threads: waits outside this layer are short
int socket_slice_ms(){return g_cross_signals?20:1000;}

// ------------------------------------------------------------------ readiness
// Every in-process object (channel, counter, listener, lock) that changes state bumps one
// process-wide generation and wakes the waiters; a waiter re-evaluates what it waits for.
// Winsock sockets are waited for with WSAPoll, which a waker's socket ends when in-process state changes.
std::mutex g_ready_lock;std::condition_variable& g_ready_cv=*new std::condition_variable;uint64_t g_ready_gen=0;  // (never destroyed, as g_fds)
// Windows events set on every readiness change, for waiters outside this layer (a Java
// MessageQueue whose thread's native Looper watches descriptors: app_native.cpp).
std::mutex g_watchers_lock;std::vector<HANDLE>& g_watchers=*new std::vector<HANDLE>;
// A thread that sleeps in WSAPoll sleeps with a socket of its own among the others (bound to the
// loopback address and connected to itself): a packet to it ends the sleep. Kept for the next sleeper.
struct Waker {SOCKET s=INVALID_SOCKET;bool told=false;};
std::vector<Waker*>& g_sleepers=*new std::vector<Waker*>;std::vector<Waker*>& g_wakers=*new std::vector<Waker*>;  // under g_ready_lock
void notify_ready() {
    {
        std::lock_guard<std::mutex> guard(g_ready_lock);++g_ready_gen;
        for(Waker* w:g_sleepers)if(!w->told){w->told=true;const char b=0;send(w->s,&b,1,0);}
    }
    g_ready_cv.notify_all();
    std::lock_guard<std::mutex> guard(g_watchers_lock);for(HANDLE h:g_watchers)SetEvent(h);
}
uint64_t ready_generation(){std::lock_guard<std::mutex> guard(g_ready_lock);return g_ready_gen;}
// Waits until the generation moves past `seen` or the deadline (monotonic ns; <0: none) passes.
// Returns false on timeout.
bool wait_change(uint64_t seen,int64_t deadline_ns) {
    std::unique_lock<std::mutex> lock(g_ready_lock);
    while(g_ready_gen==seen) {
        interruption_point();
        if(deadline_ns<0){g_ready_cv.wait_for(lock,std::chrono::seconds(1));continue;}
        const int64_t left=deadline_ns-to_ns(monotonic());
        if(left<=0)return false;
        g_ready_cv.wait_for(lock,std::chrono::nanoseconds(std::min<int64_t>(left,1000000000)));
    }
    return true;
}
Waker* new_waker() {
    SOCKET s=WSASocketW(AF_INET,SOCK_DGRAM,IPPROTO_UDP,nullptr,0,WSA_FLAG_NO_HANDLE_INHERIT);if(s==INVALID_SOCKET)return nullptr;
    sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);int size=sizeof a;u_long on=1;
    if(bind(s,reinterpret_cast<sockaddr*>(&a),size)!=0 || getsockname(s,reinterpret_cast<sockaddr*>(&a),&size)!=0 ||
       connect(s,reinterpret_cast<sockaddr*>(&a),size)!=0 || ioctlsocket(s,FIONBIO,&on)!=0){closesocket(s);return nullptr;}
    return new Waker{s};
}
// WSAPoll that a readiness change ends as well (one since `seen`: at once). `polled` gets the
// waker's own entry at its end while it sleeps. True: one of the caller's sockets has something.
bool poll_sockets(std::vector<WSAPOLLFD>& polled,uint64_t seen,int ms) {
    Waker* waker=nullptr;
    {
        std::lock_guard<std::mutex> guard(g_ready_lock);if(g_ready_gen!=seen)return false;
        if(!g_wakers.empty()){waker=g_wakers.back();g_wakers.pop_back();}
    }
    if(!waker)waker=new_waker();
    if(waker) {
        std::lock_guard<std::mutex> guard(g_ready_lock);
        if(g_ready_gen!=seen){g_wakers.push_back(waker);return false;}
        g_sleepers.push_back(waker);
    } else ms=std::min(ms,5);
    const size_t own=polled.size();
    if(waker){WSAPOLLFD p{};p.fd=waker->s;p.events=POLLRDNORM;polled.push_back(p);}
    const int r=WSAPoll(polled.data(),static_cast<ULONG>(polled.size()),ms);
    if(waker) {
        const bool woken=polled.back().revents!=0;polled.pop_back();
        std::lock_guard<std::mutex> guard(g_ready_lock);
        g_sleepers.erase(std::find(g_sleepers.begin(),g_sleepers.end(),waker));
        if(waker->told || woken){char b[8];while(recv(waker->s,b,sizeof b,0)>=0);waker->told=false;}
        g_wakers.push_back(waker);
    }
    if(r<0)return true;  // refused: the caller waits in another way
    for(size_t i=0;i<own;++i)if(polled[i].revents)return true;
    return false;
}
int64_t deadline_after(int64_t ns){return ns<0?-1:to_ns(monotonic())+ns;}
int remaining_ms(int64_t deadline_ns,int cap) {
    if(deadline_ns<0)return cap;
    const int64_t left=deadline_ns-to_ns(monotonic());
    if(left<=0)return 0;
    return static_cast<int>(std::min<int64_t>((left+999999)/1000000,cap));
}
// Linux poll bits.
constexpr uint32_t kPOLLIN=0x1,kPOLLPRI=0x2,kPOLLOUT=0x4,kPOLLERR=0x8,kPOLLHUP=0x10,kPOLLNVAL=0x20,kPOLLRDNORM=0x40,
    kPOLLWRNORM=0x100,kPOLLRDHUP=0x2000;
constexpr uint32_t kEPOLLET=1u<<31,kEPOLLONESHOT=1u<<30,kEPOLLEXCLUSIVE=1u<<28;

// ------------------------------------------------------------------ channels
// An in-process byte channel with two ends (side 0 and side 1). Side s reads queue[s] and writes
// into queue[1-s]. Pipes (side 0 reads, side 1 writes, 64 KiB as Linux), AF_UNIX socket pairs and
// connections (stream, or one message per entry for SOCK_DGRAM/SOCK_SEQPACKET), and the netd DNS
// proxy (side 1 is served in process, see dns_service).
// A written piece with the descriptors sent with its first byte (SCM_RIGHTS). They are never
// destroyed under a channel's lock: closing one may lock another channel, or the same.
struct Rights;
struct Chunk : std::string {using std::string::string;Chunk(std::string v):std::string(std::move(v)){}std::shared_ptr<Rights> rights;};
struct Channel {
    std::mutex lock;bool datagram=false;size_t capacity=65536;
    std::deque<Chunk> queue[2];size_t bytes[2]{};size_t head[2]{};  // head: bytes consumed of queue[s].front() (stream)
    bool closed[2]{},shut_rd[2]{},shut_wr[2]{};
    uint64_t arrivals[2]{};  // data or a state change reached side s (edge-triggered epoll)
    bool dns=false;  // side 1 is the in-process netd DNS proxy
    // A FIFO (mkfifo): every opener reads queue[0] and writes into queue[0]; readers and writers
    // count the open file descriptions that may read or write (O_RDWR counts as both, as Linux).
    bool fifo=false;int readers=0,writers=0;
};
void dns_service(Channel& c);
bool channel_eof(const Channel& c,int s){return c.fifo?c.writers==0:(c.closed[1-s] || c.shut_wr[1-s] || c.shut_rd[s]);}
bool channel_broken(const Channel& c,int s){return c.fifo?c.readers==0:(c.closed[1-s] || c.shut_rd[1-s] || c.shut_wr[s]);}
// A FIFO's readiness for an open file description with access mode `access` (as pipe_poll for a
// FIFO: readable with data, POLLHUP with no writer; writable while not full, POLLERR with no reader).
uint32_t fifo_readiness(Channel& c,int access) {
    std::lock_guard<std::mutex> guard(c.lock);uint32_t m=0;
    if(access!=1) {  // O_RDONLY or O_RDWR
        if(c.bytes[0]>0)m|=kPOLLIN|kPOLLRDNORM;
        if(c.writers==0)m|=kPOLLHUP;
    }
    if(access!=0) {  // O_WRONLY or O_RDWR
        if(c.bytes[0]<c.capacity)m|=kPOLLOUT|kPOLLWRNORM;
        if(c.readers==0)m|=kPOLLERR;
    }
    return m;
}
uint32_t channel_readiness(Channel& c,int s,bool pipe,bool socket) {
    std::lock_guard<std::mutex> guard(c.lock);
    uint32_t m=0;
    const bool readable=c.bytes[s]>0 || (c.datagram && !c.queue[s].empty());
    if(pipe) {
        if(s==0){if(readable)m|=kPOLLIN|kPOLLRDNORM;if(c.closed[1])m|=kPOLLHUP;}
        else{if(c.closed[0])m|=kPOLLERR;if(c.bytes[0]<c.capacity)m|=kPOLLOUT|kPOLLWRNORM;}  // as pipe_poll: writable while not full
        return m;
    }
    (void)socket;
    // As Linux's unix_poll: a peer that is gone shuts both directions (POLLHUP); a read side shut
    // reads end of file (POLLIN, POLLRDHUP); writable while the peer accepts data.
    const bool rd_shut=c.shut_rd[s] || c.shut_wr[1-s] || c.closed[1-s];
    const bool wr_shut=c.shut_wr[s] || c.shut_rd[1-s] || c.closed[1-s];
    if(readable || rd_shut)m|=kPOLLIN|kPOLLRDNORM;
    if(rd_shut)m|=kPOLLRDHUP;
    if(rd_shut && wr_shut)m|=kPOLLHUP;
    if(c.bytes[1-s]<c.capacity)m|=kPOLLOUT|kPOLLWRNORM;  // as unix_writable: a write then reports EPIPE
    return m;
}
// Reads from side s. peek: leave the data. Returns bytes, 0 at end of file, -EAGAIN when empty.
// rights: the descriptors sent with the data read (without it they are closed, as read() does);
// a stream's read ends with the piece that descriptors came with, as the kernel's.
int64_t channel_read_once(Channel& c,int s,uint8_t* out,size_t n,bool peek,bool& truncated,std::shared_ptr<Rights>* rights=nullptr) {
    std::shared_ptr<Rights> taken;  // outlives the lock
    std::lock_guard<std::mutex> guard(c.lock);
    truncated=false;
    if(c.datagram) {
        if(c.queue[s].empty())return channel_eof(c,s)?0:-kEAGAIN;
        const std::string& m=c.queue[s].front();const size_t k=std::min(n,m.size());
        std::memcpy(out,m.data(),k);truncated=k<m.size();
        if(!peek){taken=std::move(c.queue[s].front().rights);if(rights)*rights=std::move(taken);c.bytes[s]-=m.size();c.queue[s].pop_front();}
        return static_cast<int64_t>(k);
    }
    if(!c.bytes[s])return channel_eof(c,s)?0:-kEAGAIN;
    size_t done=0;size_t head=c.head[s];
    for(size_t i=0;i<c.queue[s].size() && done<n;++i) {
        const Chunk& chunk=c.queue[s][i];const size_t from=i==0?head:0;const size_t k=std::min(n-done,chunk.size()-from);
        std::memcpy(out+done,chunk.data()+from,k);done+=k;if(chunk.rights)break;
    }
    if(!peek) {
        size_t left=done;
        while(left) {
            Chunk& chunk=c.queue[s].front();const size_t k=std::min(left,chunk.size()-c.head[s]);
            if(chunk.rights){taken=std::move(chunk.rights);if(rights)*rights=std::move(taken);}
            c.head[s]+=k;left-=k;if(c.head[s]==chunk.size()){c.queue[s].pop_front();c.head[s]=0;}
        }
        c.bytes[s]-=done;
    }
    return static_cast<int64_t>(done);
}
// Writes from side s. Returns bytes written (all, or what fits when non-blocking), -EAGAIN,
// -EPIPE, -EMSGSIZE.
int64_t channel_write(File& f,Channel& c,int s,const uint8_t* data,size_t n,bool nonblocking,int64_t deadline=-1,std::shared_ptr<Rights> rights=nullptr) {
    size_t done=0;
    if(!n && !c.datagram){std::lock_guard<std::mutex> guard(c.lock);return channel_broken(c,s)?-kEPIPE:0;}
    for(;;) {
        const uint64_t seen=ready_generation();
        bool served=false,put=false;
        {
            std::lock_guard<std::mutex> guard(c.lock);
            if(channel_broken(c,s))return done?static_cast<int64_t>(done):-kEPIPE;
            const size_t space=c.bytes[1-s]<c.capacity?c.capacity-c.bytes[1-s]:0;
            if(c.datagram) {
                if(n>c.capacity)return -kEMSGSIZE;
                if(space>=n || c.bytes[1-s]==0){c.queue[1-s].emplace_back(reinterpret_cast<const char*>(data),n);c.queue[1-s].back().rights=std::move(rights);c.bytes[1-s]+=n;done=n;++c.arrivals[1-s];put=true;}
            } else if(space>0) {
                // Writes of at most PIPE_BUF bytes are atomic: all or (non-blocking) none.
                const bool atomic=n-done<=4096;
                if(!(atomic && space<n-done && f.pipe)) {
                    const size_t k=std::min(space,n-done);
                    c.queue[1-s].emplace_back(reinterpret_cast<const char*>(data+done),k);c.queue[1-s].back().rights=std::move(rights);c.bytes[1-s]+=k;done+=k;++c.arrivals[1-s];put=true;
                }
            }
            served=c.dns && s==0;
        }
        if(put)notify_ready();  // (a writer that waits would otherwise wake itself again and again)
        if(served)dns_service(c);
        if(done==n)return static_cast<int64_t>(n);
        try {if(nonblocking || !wait_change(seen,deadline))return done?static_cast<int64_t>(done):-kEAGAIN;}
        catch(const Interrupted&) {if(done)return static_cast<int64_t>(done);throw;}
    }
}
void channel_close(Channel& c,int s){{std::lock_guard<std::mutex> guard(c.lock);c.closed[s]=true;++c.arrivals[0];++c.arrivals[1];}notify_ready();}
void fifo_close(Channel& c,int access) {
    {std::lock_guard<std::mutex> guard(c.lock);if(access!=1)--c.readers;if(access!=0)--c.writers;++c.arrivals[0];++c.arrivals[1];}
    notify_ready();
}

// ------------------------------------------------------------------ eventfd
struct Counter {std::mutex lock;uint64_t value=0;bool semaphore=false;uint64_t arrivals=0;};

// ------------------------------------------------------------------ timerfd
// A timer descriptor (timerfd_create): its expirations are counted from the clock when read or
// polled, so they are exact; a thread-pool timer only wakes the waiters (readiness generation) at
// each deadline. Flutter's message loops (Aves) wait on one per thread.
struct Timer {
    std::mutex lock;int clock=1;int64_t next=0,interval=0;  // next: absolute ns on `clock`; 0: disarmed
    uint64_t pending=0,arrivals=0;PTP_TIMER wake=nullptr;
    ~Timer(){{std::lock_guard<std::mutex> guard(lock);next=0;}if(wake){SetThreadpoolTimer(wake,nullptr,0,0);WaitForThreadpoolTimerCallbacks(wake,TRUE);CloseThreadpoolTimer(wake);}}
};
int64_t clock_ns(int clock){LinuxTimespec now{};clock_now(clock,now);return to_ns(now);}
// Moves the expirations due by now into `pending` (lock held).
void timer_update(Timer& t) {
    if(!t.next)return;
    const int64_t now=clock_ns(t.clock);if(now<t.next)return;
    uint64_t k=1;
    if(t.interval>0){k+=static_cast<uint64_t>((now-t.next)/t.interval);t.next+=static_cast<int64_t>(k)*t.interval;}
    else t.next=0;
    t.pending+=k;++t.arrivals;
}
// Arms the waker for the next deadline (lock held).
void timer_arm(Timer& t) {
    if(!t.wake)return;
    if(!t.next){SetThreadpoolTimer(t.wake,nullptr,0,0);return;}
    const int64_t left=std::max<int64_t>(t.next-clock_ns(t.clock),0);
    ULARGE_INTEGER due;due.QuadPart=static_cast<ULONGLONG>(-((left+99)/100));
    FILETIME when;when.dwLowDateTime=due.LowPart;when.dwHighDateTime=due.HighPart;
    const DWORD period=t.interval>0?static_cast<DWORD>(std::clamp<int64_t>(t.interval/1000000,1,0x7fffffff)):0;
    SetThreadpoolTimerEx(t.wake,&when,period,0);
}
// Windows may call a little before the deadline: whoever looks then sees nothing, and a Java MessageQueue
// (watch_readiness) would not look again. So the waker is armed anew for what is left.
void CALLBACK timer_wakes(PTP_CALLBACK_INSTANCE,PVOID context,PTP_TIMER) {
    Timer& t=*static_cast<Timer*>(context);
    {std::lock_guard<std::mutex> guard(t.lock);if(t.next && !t.interval && clock_ns(t.clock)<t.next)timer_arm(t);}
    notify_ready();
}
uint32_t timer_readiness(Timer& t){std::lock_guard<std::mutex> guard(t.lock);timer_update(t);return t.pending?kPOLLIN|kPOLLRDNORM:0;}
int64_t timer_read(File& f,uint8_t* buffer,size_t n) {
    if(n<8)return -kEINVAL;
    Timer& t=*f.timer;
    for(;;) {
        const uint64_t seen=ready_generation();
        {
            std::lock_guard<std::mutex> guard(t.lock);timer_update(t);
            if(t.pending){std::memcpy(buffer,&t.pending,8);t.pending=0;return 8;}
        }
        if(f.status&kO_NONBLOCK)return -kEAGAIN;
        wait_change(seen,-1);
    }
}
struct LinuxItimerspec {LinuxTimespec interval,value;};
constexpr uint64_t kCounterMax=0xfffffffffffffffeULL;
uint32_t counter_readiness(Counter& c) {
    std::lock_guard<std::mutex> guard(c.lock);uint32_t m=0;
    if(c.value>0)m|=kPOLLIN|kPOLLRDNORM;
    if(c.value<kCounterMax)m|=kPOLLOUT|kPOLLWRNORM;
    return m;
}
int64_t counter_rw(File& f,uint8_t* buffer,size_t n,bool write) {
    if(n<8)return -kEINVAL;
    Counter& c=*f.counter;uint64_t v=0;
    if(write){std::memcpy(&v,buffer,8);if(v==~0ULL)return -kEINVAL;}
    for(;;) {
        const uint64_t seen=ready_generation();
        {
            std::lock_guard<std::mutex> guard(c.lock);
            if(write) {
                if(kCounterMax-c.value>=v){c.value+=v;++c.arrivals;break;}
            } else if(c.value>0) {
                v=c.semaphore?1:c.value;c.value-=v;std::memcpy(buffer,&v,8);break;
            }
        }
        if(f.status&kO_NONBLOCK)return -kEAGAIN;
        wait_change(seen,-1);
    }
    notify_ready();return 8;
}

// ------------------------------------------------------------------ Winsock sockets
// AF_INET and AF_INET6 sockets of the app's native code are Winsock sockets, kept non-blocking
// underneath: a blocking call waits with WSAPoll (honouring SO_RCVTIMEO/SO_SNDTIMEO), so
// O_NONBLOCK, MSG_DONTWAIT and blocking all behave as on Linux. Addresses, options and errors
// are translated between Linux and Winsock values. The AppContainer decides what the network
// allows: without the internetClient capability Windows refuses the connections and the DNS
// queries, as for the Java path (owned_sockets.cpp).
constexpr int kAF_UNIX=1,kAF_INET=2,kAF_INET6=10;
constexpr int kSOCK_STREAM=1,kSOCK_DGRAM=2,kSOCK_SEQPACKET=5,kSOCK_NONBLOCK=0x800,kSOCK_CLOEXEC=0x80000;
constexpr int kMSG_OOB=1,kMSG_PEEK=2,kMSG_DONTROUTE=4,kMSG_TRUNC=0x20,kMSG_DONTWAIT=0x40,kMSG_WAITALL=0x100,
    kMSG_NOSIGNAL=0x4000;
std::once_flag g_winsock_once;bool g_winsock=false;
bool winsock(){std::call_once(g_winsock_once,[]{WSADATA d;g_winsock=WSAStartup(MAKEWORD(2,2),&d)==0;});return g_winsock;}
int64_t wsa_errno(int e) {
    switch(e) {
    case WSAEWOULDBLOCK:return kEAGAIN;case WSAEINPROGRESS:return kEINPROGRESS;case WSAEALREADY:return kEALREADY;
    case WSAENOTSOCK:return kENOTSOCK;case WSAEDESTADDRREQ:return kEDESTADDRREQ;case WSAEMSGSIZE:return kEMSGSIZE;
    case WSAEPROTOTYPE:return kEPROTOTYPE;case WSAENOPROTOOPT:return kENOPROTOOPT;case WSAEPROTONOSUPPORT:return kEPROTONOSUPPORT;
    case WSAESOCKTNOSUPPORT:return kESOCKTNOSUPPORT;case WSAEOPNOTSUPP:return kEOPNOTSUPP;case WSAEAFNOSUPPORT:case WSAEPFNOSUPPORT:return kEAFNOSUPPORT;
    case WSAEADDRINUSE:return kEADDRINUSE;case WSAEADDRNOTAVAIL:return kEADDRNOTAVAIL;case WSAENETDOWN:return kENETDOWN;
    case WSAENETUNREACH:return kENETUNREACH;case WSAENETRESET:return kENETRESET;case WSAECONNABORTED:return kECONNABORTED;
    case WSAECONNRESET:return kECONNRESET;case WSAENOBUFS:return kENOBUFS;case WSAEISCONN:return kEISCONN;case WSAENOTCONN:return kENOTCONN;
    case WSAESHUTDOWN:return kEPIPE;case WSAETIMEDOUT:return kETIMEDOUT;case WSAECONNREFUSED:return kECONNREFUSED;
    case WSAEHOSTDOWN:return kEHOSTDOWN;case WSAEHOSTUNREACH:return kEHOSTUNREACH;case WSAEACCES:return kEACCES;
    case WSAEFAULT:return kEFAULT;case WSAEINVAL:return kEINVAL;case WSAEMFILE:return kEMFILE;case WSAEINTR:return kEINTR;
    case WSA_NOT_ENOUGH_MEMORY:return kENOMEM;
    default:return kEIO;
    }
}
// A Linux sockaddr (AF_INET or AF_INET6) as a Winsock one.
int64_t to_win_address(const void* address,uint64_t length,sockaddr_storage& out,int& out_length) {
    if(!address)return -kEFAULT;
    if(length<2 || length>128)return -kEINVAL;
    uint16_t family;std::memcpy(&family,address,2);
    std::memset(&out,0,sizeof out);
    if(family==kAF_INET) {
        if(length<16)return -kEINVAL;
        std::memcpy(&out,address,16);out.ss_family=AF_INET;out_length=sizeof(sockaddr_in);return 0;
    }
    if(family==kAF_INET6) {
        if(length<24)return -kEINVAL;  // SIN6_LEN_RFC2133: no scope id
        std::memcpy(&out,address,std::min<uint64_t>(length,28));out.ss_family=AF_INET6;out_length=sizeof(sockaddr_in6);return 0;
    }
    return -kEAFNOSUPPORT;
}
// A Winsock address as a Linux one into (address, *length): copied up to *length, which then
// holds the full size (as the kernel does).
void from_win_address(const sockaddr* a,int a_length,void* address,uint32_t* length) {
    uint8_t buffer[28]{};size_t size=0;
    if(a && a->sa_family==AF_INET && a_length>=static_cast<int>(sizeof(sockaddr_in))){std::memcpy(buffer,a,16);const uint16_t f=kAF_INET;std::memcpy(buffer,&f,2);size=16;}
    else if(a && a->sa_family==AF_INET6 && a_length>=static_cast<int>(sizeof(sockaddr_in6))){std::memcpy(buffer,a,28);const uint16_t f=kAF_INET6;std::memcpy(buffer,&f,2);size=28;}
    else {const uint16_t f=0;std::memcpy(buffer,&f,2);size=2;}
    if(length) {
        if(address)std::memcpy(address,buffer,std::min<size_t>(*length,size));
        *length=static_cast<uint32_t>(size);
    }
}
// Waits until the socket reports one of `events` (Winsock POLL bits), an error or hang-up, or the
// deadline. Returns the Winsock revents, 0 on timeout.
short wait_socket(SOCKET s,short events,int64_t deadline_ns) {
    for(;;) {
        WSAPOLLFD p{};p.fd=s;p.events=events;
        interruption_point();
        const int ms=remaining_ms(deadline_ns,socket_slice_ms());
        const int r=WSAPoll(&p,1,ms);
        if(r>0)return p.revents;
        if(r<0)return POLLERR;
        if(deadline_ns>=0 && remaining_ms(deadline_ns,1)==0)return 0;
    }
}
int64_t socket_deadline(const File& f,bool send){const int64_t t=send?f.snd_timeout_ns:f.rcv_timeout_ns;return t>0?deadline_after(t):-1;}
int win_msg_flags(int flags){return (flags&kMSG_OOB?MSG_OOB:0)|(flags&kMSG_PEEK?MSG_PEEK:0)|(flags&kMSG_DONTROUTE?MSG_DONTROUTE:0);}
struct IoVecL {void* base;size_t length;};
struct LinuxMsghdr {void* name;uint32_t namelen;uint32_t pad0;IoVecL* iov;uint64_t iovlen;void* control;uint64_t controllen;int32_t flags;int32_t pad1;};
// Receives into iov from a Winsock socket. from/from_length: the sender (datagrams).
int64_t socket_recv(File& f,const IoVecL* iov,size_t count,int flags,void* from,uint32_t* from_length,int* out_flags) {
    if(out_flags)*out_flags=0;
    std::vector<WSABUF> buffers;size_t total=0;
    for(size_t i=0;i<count;++i){if(!iov[i].length)continue;WSABUF b;b.buf=static_cast<char*>(iov[i].base);b.len=static_cast<ULONG>(std::min<size_t>(iov[i].length,0x7ffff000));buffers.push_back(b);total+=b.len;}
    const bool nonblocking=(f.status&kO_NONBLOCK) || (flags&kMSG_DONTWAIT);
    const int64_t deadline=socket_deadline(f,false);
    if((flags&kMSG_WAITALL) && f.type==kSOCK_STREAM && !(flags&kMSG_PEEK) && buffers.size()==1) {
        // MSG_WAITALL: until the whole buffer is filled, end of stream or an error.
        size_t got=0;
        while(got<total) {
            WSABUF b{static_cast<ULONG>(total-got),buffers[0].buf+got};DWORD n=0,wf=static_cast<DWORD>(win_msg_flags(flags));
            if(WSARecv(f.sock,&b,1,&n,&wf,nullptr,nullptr)==0){if(n==0)break;got+=n;continue;}
            const int e=WSAGetLastError();
            if(e!=WSAEWOULDBLOCK)return got?static_cast<int64_t>(got):-wsa_errno(e);
            if(nonblocking)return got?static_cast<int64_t>(got):-kEAGAIN;
            try {if(!(wait_socket(f.sock,POLLRDNORM,deadline)))return got?static_cast<int64_t>(got):-kEAGAIN;}
            catch(const Interrupted&) {if(got)return static_cast<int64_t>(got);throw;}
        }
        return static_cast<int64_t>(got);
    }
    WSABUF none{0,nullptr};
    for(;;) {
        DWORD n=0,wf=static_cast<DWORD>(win_msg_flags(flags));sockaddr_storage a{};int a_length=sizeof a;
        const int r=from?WSARecvFrom(f.sock,buffers.empty()?&none:buffers.data(),buffers.empty()?1:static_cast<DWORD>(buffers.size()),&n,&wf,reinterpret_cast<sockaddr*>(&a),&a_length,nullptr,nullptr)
                        :WSARecv(f.sock,buffers.empty()?&none:buffers.data(),buffers.empty()?1:static_cast<DWORD>(buffers.size()),&n,&wf,nullptr,nullptr);
        if(r==0) {
            if(from && from_length){if(f.type==kSOCK_STREAM)*from_length=0;else from_win_address(reinterpret_cast<sockaddr*>(&a),a_length,from,from_length);}
            return n;
        }
        const int e=WSAGetLastError();
        if(e==WSAEMSGSIZE) {  // a datagram larger than the buffer: Linux returns the truncated part (MSG_TRUNC)
            if(out_flags)*out_flags|=kMSG_TRUNC;
            if(from && from_length)from_win_address(reinterpret_cast<sockaddr*>(&a),a_length,from,from_length);
            return static_cast<int64_t>(total);
        }
        if(e==WSAECONNRESET && f.type==kSOCK_DGRAM)return -kECONNREFUSED;  // an ICMP port unreachable, as Linux reports it
        if(e!=WSAEWOULDBLOCK)return -wsa_errno(e);
        if(nonblocking)return -kEAGAIN;
        if(!wait_socket(f.sock,POLLRDNORM,deadline))return -kEAGAIN;
    }
}
int64_t socket_send(File& f,const IoVecL* iov,size_t count,int flags,const void* to,uint64_t to_length) {
    std::vector<WSABUF> buffers;
    for(size_t i=0;i<count;++i){if(!iov[i].length)continue;WSABUF b;b.buf=static_cast<char*>(iov[i].base);b.len=static_cast<ULONG>(std::min<size_t>(iov[i].length,0x7ffff000));buffers.push_back(b);}
    sockaddr_storage a{};int a_length=0;
    if(to && f.type!=kSOCK_STREAM){if(int64_t r=to_win_address(to,to_length,a,a_length))return r;}
    const bool nonblocking=(f.status&kO_NONBLOCK) || (flags&kMSG_DONTWAIT);
    const int64_t deadline=socket_deadline(f,true);
    WSABUF none{0,nullptr};
    for(;;) {
        DWORD n=0;
        const int r=a_length?WSASendTo(f.sock,buffers.empty()?&none:buffers.data(),buffers.empty()?1:static_cast<DWORD>(buffers.size()),&n,static_cast<DWORD>(win_msg_flags(flags)),reinterpret_cast<sockaddr*>(&a),a_length,nullptr,nullptr)
                            :WSASend(f.sock,buffers.empty()?&none:buffers.data(),buffers.empty()?1:static_cast<DWORD>(buffers.size()),&n,static_cast<DWORD>(win_msg_flags(flags)),nullptr,nullptr);
        if(r==0)return n;
        const int e=WSAGetLastError();
        if(e!=WSAEWOULDBLOCK)return -wsa_errno(e);
        if(nonblocking)return -kEAGAIN;
        if(!wait_socket(f.sock,POLLWRNORM,deadline))return -kEAGAIN;
    }
}
// Readiness of a Winsock socket from WSAPoll's revents, in Linux bits.
uint32_t socket_bits(const File& f,short revents,uint32_t want) {
    uint32_t m=0;
    if(revents&(POLLRDNORM|POLLRDBAND))m|=kPOLLIN|kPOLLRDNORM;
    if(revents&POLLWRNORM)m|=kPOLLOUT|kPOLLWRNORM;
    if(revents&POLLERR)m|=kPOLLERR;
    // Winsock reports POLLHUP once the peer ended its stream; Linux reports that as POLLIN and
    // POLLRDHUP, and POLLHUP only once both directions are closed (or on a reset).
    if(revents&POLLHUP){m|=kPOLLIN|kPOLLRDNORM|kPOLLRDHUP;if(f.type!=kSOCK_STREAM || f.shut_wr || (revents&POLLERR))m|=kPOLLHUP;}
    if(revents&POLLNVAL)m|=kPOLLNVAL;
    // POLLRDHUP: the peer ended its stream (a zero-length peek).
    if((want&kPOLLRDHUP) && (m&kPOLLIN) && f.type==kSOCK_STREAM) {
        char b;WSABUF wb{1,&b};DWORD n=0,flags=MSG_PEEK;
        if(WSARecv(f.sock,&wb,1,&n,&flags,nullptr,nullptr)==0 && n==0)m|=kPOLLRDHUP;
    }
    return m;
}

// ------------------------------------------------------------------ AF_UNIX
// AF_UNIX sockets live in the process (Windows' AF_UNIX has other semantics and no AppContainer
// path namespace for apps): socketpair, and bind/listen/connect/accept over names registered in
// the process. Abstract names are the process's own; a path is a file of the guest's file system
// (its mounts and ACLs decide where one may be made) holding a 16-byte marker, as a FIFO's: it
// exists where Linux creates the socket, stat reports S_IFSOCK, unlink removes the name and it
// stays when the socket closes (then ECONNREFUSED). The sockets of Java (android.net.LocalSocket,
// owned_sockets.cpp) are the same objects, so Java and native code reach each other's names.
// connect to /dev/socket/dnsproxyd reaches the in-process netd DNS proxy.
struct UnixListener {std::mutex lock;std::deque<std::shared_ptr<File>> pending;int backlog=128,type=0;bool listening=false,closed=false;std::string name;uint64_t arrivals=0;};
bool unix_listening(File& f){if(!f.listener)return false;std::lock_guard<std::mutex> guard(f.listener->lock);return f.listener->listening;}
std::mutex g_unix_lock;std::map<std::string,std::weak_ptr<UnixListener>>& g_unix_names=*new std::map<std::string,std::weak_ptr<UnixListener>>;
// A sockaddr_un as a registry name: "@name" for abstract names, the path otherwise.
int64_t unix_name(const void* address,uint64_t length,std::string& name) {
    if(!address)return -kEFAULT;
    if(length<=2 || length>110)return -kEINVAL;
    const char* path=static_cast<const char*>(address)+2;const size_t n=static_cast<size_t>(length-2);
    if(path[0]==0){name="@"+std::string(path+1,n-1);return 0;}
    name.assign(path,strnlen(path,n));
    return name.empty()?-kEINVAL:0;
}
// The key of a path's socket: its file's identity, or -errno. create: bind makes the file.
int64_t unix_path_key(const std::string& path,bool create,std::string& key);
// Abstract names are apart for each socket type, as the kernel's; a path's type is checked.
int64_t unix_key(const std::string& name,int type,bool create,std::string& key) {
    if(name[0]!='@')return unix_path_key(name,create,key);
    key=std::to_string(type)+name;return 0;
}
// A name as getsockname, getpeername and accept give it. Returns the address's length.
uint32_t unix_address(const std::string& name,uint8_t (&buffer)[110]) {
    std::memset(buffer,0,sizeof buffer);const uint16_t family=kAF_UNIX;std::memcpy(buffer,&family,2);
    if(name.empty())return 2;
    if(name[0]=='@'){std::memcpy(buffer+3,name.data()+1,std::min<size_t>(name.size()-1,107));return static_cast<uint32_t>(std::min<size_t>(2+name.size(),110));}
    std::memcpy(buffer+2,name.data(),std::min<size_t>(name.size(),107));return static_cast<uint32_t>(std::min<size_t>(2+name.size()+1,110));
}
std::shared_ptr<File> new_unix_end(int type,int status) {
    auto f=std::make_shared<File>();f->kind=Kind::unix_socket;f->family=kAF_UNIX;f->type=type;f->status=kO_RDWR|status;return f;
}
std::shared_ptr<Channel> new_channel(int type) {
    auto c=std::make_shared<Channel>();c->datagram=type!=kSOCK_STREAM;c->capacity=212992;return c;  // net.core.wmem_default
}

// ------------------------------------------------------------------ the netd DNS proxy
// On Android, bionic's getaddrinfo, gethostbyname and gethostbyaddr ask netd through
// /dev/socket/dnsproxyd (libnetd_client.so's dnsOpenProxy); netd resolves for the app's network.
// Here the host plays netd's part, in process: the loader gives libc a libnetd_client.so whose
// dnsOpenProxy connects to this service (app_native.cpp), and each query is answered with
// Windows' resolver (GetAddrInfoW, GetNameInfoW): the same resolver, hosts file and policy as the
// Java path's InetAddress (owned_sockets.cpp), and the same AppContainer rule (without
// internetClient Windows fails the query, and the app gets EAI_NODATA, as from netd without the
// INTERNET permission). The protocol is netd's DnsProxyListener: the command line, NUL-ended;
// the answer "222" + NUL then the records, or another code + NUL and 4 bytes on failure.
void put_be32(std::string& out,uint32_t v){const char b[4]={static_cast<char>(v>>24),static_cast<char>(v>>16),static_cast<char>(v>>8),static_cast<char>(v)};out.append(b,4);}
std::wstring wide(const std::string& s) {
    const int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,nullptr,0);if(n<=0)return {};
    std::wstring w(static_cast<size_t>(n),L'\0');MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,w.data(),n);w.resize(static_cast<size_t>(n)-1);return w;
}
std::string narrow(const wchar_t* w) {
    const int n=WideCharToMultiByte(CP_UTF8,0,w,-1,nullptr,0,nullptr,nullptr);if(n<=0)return {};
    std::string s(static_cast<size_t>(n),'\0');WideCharToMultiByte(CP_UTF8,0,w,-1,s.data(),n,nullptr,nullptr);s.resize(static_cast<size_t>(n)-1);return s;
}
std::atomic<uint32_t> g_dns_queries{0};
bool refused_name(const std::wstring& host){return AndroDosArtVmRefusedName(host.c_str(),host.size())!=0;}  // not found: an ad server or a blocked site
const wchar_t* looked_up(const std::wstring& host){const wchar_t* other=AndroDosArtVmSafeName(host.c_str(),host.size());return other?other:host.c_str();}  // safe search
std::string dns_failure(){std::string r("401",4);put_be32(r,4);r.append(4,'\0');return r;}  // DnsProxyOperationFailed
std::string dns_answer(const std::string& command) {
    std::vector<std::string> word;size_t at=0;
    while(at<command.size()){const size_t sp=command.find(' ',at);word.push_back(command.substr(at,sp==std::string::npos?std::string::npos:sp-at));if(sp==std::string::npos)break;at=sp+1;}
    if(word.empty())return dns_failure();
    const uint32_t n=++g_dns_queries;
    if(!winsock())return dns_failure();
    if(word[0]=="getaddrinfo" && word.size()==8) {
        ADDRINFOW hints{};const int flags=std::atoi(word[3].c_str()),family=std::atoi(word[4].c_str());
        hints.ai_flags=flags==-1?0:flags;hints.ai_family=family==kAF_INET?AF_INET:family==kAF_INET6?AF_INET6:AF_UNSPEC;
        hints.ai_socktype=std::atoi(word[5].c_str())==-1?0:std::atoi(word[5].c_str());hints.ai_protocol=std::atoi(word[6].c_str())==-1?0:std::atoi(word[6].c_str());
        const std::wstring host=wide(word[1]),service=wide(word[2]);
        if(word[1]!="^" && refused_name(host))return dns_failure();
        ADDRINFOW* result=nullptr;
        const int r=GetAddrInfoW(word[1]=="^"?nullptr:looked_up(host),word[2]=="^"?nullptr:service.c_str(),&hints,&result);
        // The first ones, and later the failures with Windows' reason: never the name, which says where the user goes.
        static std::atomic<int> failures{0};
        if(n<=16 || (r!=0 && ++failures<=64))logf("ANDRODOS_BIONIC_DNS getaddrinfo family=%d result=%s error=%d query=%u",family,r==0?"answered":"failed",r,n);
        if(r!=0)return dns_failure();
        std::string out("222",4);
        for(ADDRINFOW* a=result;a;a=a->ai_next) {
            if(a->ai_family!=AF_INET && a->ai_family!=AF_INET6)continue;
            uint8_t address[28];uint32_t length=sizeof address;from_win_address(a->ai_addr,static_cast<int>(a->ai_addrlen),address,&length);
            put_be32(out,1);put_be32(out,static_cast<uint32_t>(a->ai_flags));put_be32(out,a->ai_family==AF_INET?kAF_INET:kAF_INET6);
            put_be32(out,static_cast<uint32_t>(a->ai_socktype));put_be32(out,static_cast<uint32_t>(a->ai_protocol));put_be32(out,length);
            out.append(reinterpret_cast<const char*>(address),length);
            if(a->ai_canonname){const std::string name=narrow(a->ai_canonname);put_be32(out,static_cast<uint32_t>(name.size()+1));out.append(name.c_str(),name.size()+1);}
            else put_be32(out,0);
        }
        put_be32(out,0);FreeAddrInfoW(result);return out;
    }
    // gethostbyname NETID NAME AF; gethostbyaddr ADDRESS LENGTH AF NETID: a hostent.
    auto hostent=[](const std::string& name,int af,const std::vector<std::string>& addresses) {
        std::string out("222",4);put_be32(out,static_cast<uint32_t>(name.size()+1));out.append(name.c_str(),name.size()+1);
        put_be32(out,0);  // no aliases
        put_be32(out,static_cast<uint32_t>(af));put_be32(out,af==kAF_INET?4:16);
        for(const auto& a:addresses){put_be32(out,static_cast<uint32_t>(a.size()));out+=a;}
        put_be32(out,0);return out;
    };
    if(word[0]=="gethostbyname" && word.size()==4) {
        const int af=std::atoi(word[3].c_str());if(af!=kAF_INET && af!=kAF_INET6)return dns_failure();
        ADDRINFOW hints{};hints.ai_family=af==kAF_INET?AF_INET:AF_INET6;hints.ai_flags=AI_CANONNAME;hints.ai_socktype=SOCK_STREAM;
        ADDRINFOW* result=nullptr;const std::wstring host=wide(word[2]);
        if(refused_name(host))return dns_failure();
        const int r=GetAddrInfoW(looked_up(host),nullptr,&hints,&result);
        if(n<=16)logf("ANDRODOS_BIONIC_DNS gethostbyname af=%d result=%s",af,r==0?"answered":"failed");
        if(r!=0)return dns_failure();
        std::vector<std::string> addresses;std::string canonical=word[2];
        for(ADDRINFOW* a=result;a;a=a->ai_next) {
            if(a->ai_canonname && canonical==word[2])canonical=narrow(a->ai_canonname);
            if(a->ai_family==AF_INET)addresses.emplace_back(reinterpret_cast<const char*>(&reinterpret_cast<sockaddr_in*>(a->ai_addr)->sin_addr),4);
            else if(a->ai_family==AF_INET6)addresses.emplace_back(reinterpret_cast<const char*>(&reinterpret_cast<sockaddr_in6*>(a->ai_addr)->sin6_addr),16);
        }
        FreeAddrInfoW(result);
        if(addresses.empty())return dns_failure();
        return hostent(canonical,af,addresses);
    }
    if(word[0]=="gethostbyaddr" && word.size()==5) {
        const int af=std::atoi(word[3].c_str());sockaddr_storage a{};int length=0;std::string raw;
        if(af==kAF_INET){auto* v=reinterpret_cast<sockaddr_in*>(&a);v->sin_family=AF_INET;if(InetPtonA(AF_INET,word[1].c_str(),&v->sin_addr)!=1)return dns_failure();length=sizeof(sockaddr_in);raw.assign(reinterpret_cast<char*>(&v->sin_addr),4);}
        else if(af==kAF_INET6){auto* v=reinterpret_cast<sockaddr_in6*>(&a);v->sin6_family=AF_INET6;if(InetPtonA(AF_INET6,word[1].c_str(),&v->sin6_addr)!=1)return dns_failure();length=sizeof(sockaddr_in6);raw.assign(reinterpret_cast<char*>(&v->sin6_addr),16);}
        else return dns_failure();
        wchar_t host[1025];
        const int r=GetNameInfoW(reinterpret_cast<sockaddr*>(&a),length,host,1025,nullptr,0,NI_NAMEREQD);
        if(n<=16)logf("ANDRODOS_BIONIC_DNS gethostbyaddr af=%d result=%s",af,r==0?"answered":"failed");
        if(r!=0)return dns_failure();
        return hostent(narrow(host),af,{raw});
    }
    logf("ANDRODOS_BIONIC_DNS unsupported proxy command %s (answered as a failure)",word[0].c_str());
    std::string r("500",4);put_be32(r,4);r.append(4,'\0');return r;
}
// Called after the client (side 0) wrote: once a whole command (NUL-ended) is there, answer it,
// then end the connection as netd does.
void dns_service(Channel& c) {
    std::string command;
    {
        std::lock_guard<std::mutex> guard(c.lock);
        if(c.closed[1])return;
        std::string all;
        for(size_t i=0;i<c.queue[1].size();++i)all.append(c.queue[1][i],i==0?c.head[1]:0,std::string::npos);
        const size_t end=all.find('\0');
        if(end==std::string::npos)return;
        command=all.substr(0,end);c.queue[1].clear();c.bytes[1]=0;c.head[1]=0;
    }
    const std::string answer=dns_answer(command);
    {std::lock_guard<std::mutex> guard(c.lock);c.queue[0].push_back(answer);c.bytes[0]+=answer.size();c.closed[1]=true;++c.arrivals[0];}
    notify_ready();
}
// libnetd_client.so's dnsOpenProxy (the netd client the loader gives libc): a descriptor
// connected to the proxy, or -1 with errno as netd's client sets it.
int64_t open_dns_proxy() {
    auto f=new_unix_end(kSOCK_STREAM,0);f->channel=new_channel(kSOCK_STREAM);f->channel->dns=true;f->side=0;
    return install(f,true,0);
}

// ------------------------------------------------------------------ epoll
struct Interest {int fd;std::weak_ptr<File> file;uint32_t events;uint64_t data;bool disabled=false;uint32_t last=0;uint64_t last_drained=0,last_seq=0;};
struct Epoll {std::mutex lock;std::map<int,Interest> interests;};

// ------------------------------------------------------------------ record locks
// fcntl F_SETLK/F_SETLKW/F_GETLK (POSIX locks: owned by the process, released when any of its
// descriptors of the file is closed) and F_OFD_* (owned by the open file description). Linux
// semantics are kept in process (each owner's locks as non-overlapping ranges, merged and split
// as the kernel does); each owner holds the same ranges as Windows byte-range locks
// (LockFileEx) on its own handle of the file, so owners exclude each other, in this process
// and across processes, through Windows. Windows locks are mandatory: they are placed at
// 2^62 + the Linux offset, where no data is read or written, so the app's own I/O is never
// refused because of a lock (Linux locks are advisory).
constexpr uint64_t kLockBase=1ULL<<62,kLockEnd=~0ULL;
struct LockRange {uint64_t start,end;int type;};  // [start, end), type 0 read, 1 write
struct LockOwner {HANDLE handle=INVALID_HANDLE_VALUE;bool posix=false;std::string id;std::vector<LockRange> ranges;};
std::mutex g_lock_mutex;std::condition_variable& g_lock_cv=*new std::condition_variable;
std::map<std::string,std::unique_ptr<LockOwner>>& g_posix_locks=*new std::map<std::string,std::unique_ptr<LockOwner>>;          // by file identity
std::multimap<std::string,LockOwner*>& g_lock_owners=*new std::multimap<std::string,LockOwner*>;                       // every owner, by file identity
bool win_range(uint64_t start,uint64_t end,OVERLAPPED& o,DWORD& low,DWORD& high) {
    if(start>=kLockBase-1)return false;
    const uint64_t e=std::min<uint64_t>(end,kLockBase-1);const uint64_t at=kLockBase+start,length=e-start;
    std::memset(&o,0,sizeof o);o.Offset=static_cast<DWORD>(at);o.OffsetHigh=static_cast<DWORD>(at>>32);
    low=static_cast<DWORD>(length);high=static_cast<DWORD>(length>>32);return length>0;
}
bool win_lock(HANDLE h,const LockRange& r) {
    OVERLAPPED o;DWORD low,high;if(!win_range(r.start,r.end,o,low,high))return true;
    return LockFileEx(h,(r.type?LOCKFILE_EXCLUSIVE_LOCK:0)|LOCKFILE_FAIL_IMMEDIATELY,0,low,high,&o)!=0;
}
void win_unlock(HANDLE h,const LockRange& r) {
    OVERLAPPED o;DWORD low,high;if(!win_range(r.start,r.end,o,low,high))return;
    UnlockFileEx(h,0,low,high,&o);
}
// The owner's ranges with [start, end) set to `type` (-1: unlocked), merged as Linux does.
std::vector<LockRange> lock_result(const std::vector<LockRange>& old,uint64_t start,uint64_t end,int type) {
    std::vector<LockRange> out;
    for(const auto& r:old) {
        if(r.end<=start || r.start>=end){out.push_back(r);continue;}
        if(r.start<start)out.push_back({r.start,start,r.type});
        if(r.end>end)out.push_back({end,r.end,r.type});
    }
    if(type>=0)out.push_back({start,end,type});
    std::sort(out.begin(),out.end(),[](const LockRange& a,const LockRange& b){return a.start<b.start;});
    std::vector<LockRange> merged;
    for(const auto& r:out){if(!merged.empty() && merged.back().end==r.start && merged.back().type==r.type)merged.back().end=r.end;else merged.push_back(r);}
    return merged;
}
bool same_range(const LockRange& a,const LockRange& b){return a.start==b.start && a.end==b.end && a.type==b.type;}
// Applies a request to an owner (g_lock_mutex held): -EAGAIN if another owner holds a conflicting lock.
int64_t lock_apply(LockOwner& owner,uint64_t start,uint64_t end,int type) {
    const std::vector<LockRange> next=lock_result(owner.ranges,start,end,type);
    std::vector<LockRange> removed,added;
    for(const auto& r:owner.ranges)if(std::none_of(next.begin(),next.end(),[&](const LockRange& n){return same_range(n,r);}))removed.push_back(r);
    for(const auto& r:next)if(std::none_of(owner.ranges.begin(),owner.ranges.end(),[&](const LockRange& o){return same_range(o,r);}))added.push_back(r);
    for(const auto& r:removed)win_unlock(owner.handle,r);
    for(size_t i=0;i<added.size();++i) {
        if(win_lock(owner.handle,added[i]))continue;
        for(size_t j=0;j<i;++j)win_unlock(owner.handle,added[j]);
        bool kept=true;for(const auto& r:removed)kept&=win_lock(owner.handle,r);
        if(!kept)logf("ANDRODOS_BIONIC_LOCK a lock was lost while a conflicting request was refused (another process took the range)");
        return -kEAGAIN;
    }
    owner.ranges=next;
    if(!removed.empty())g_lock_cv.notify_all();
    return 0;
}
void release_owner(LockOwner& owner) {
    for(const auto& r:owner.ranges)win_unlock(owner.handle,r);
    owner.ranges.clear();
    if(owner.handle!=INVALID_HANDLE_VALUE){CloseHandle(owner.handle);owner.handle=INVALID_HANDLE_VALUE;}
    g_lock_cv.notify_all();
}
void forget_owner(LockOwner* owner) {
    for(auto it=g_lock_owners.begin();it!=g_lock_owners.end();)if(it->second==owner)it=g_lock_owners.erase(it);else ++it;
}
// Closing any descriptor of a file releases the process's POSIX locks on it.
void release_posix_locks(File& f) {
    if(f.lock_id.empty())return;
    std::lock_guard<std::mutex> guard(g_lock_mutex);
    auto it=g_posix_locks.find(f.lock_id);if(it==g_posix_locks.end())return;
    release_owner(*it->second);forget_owner(it->second.get());g_posix_locks.erase(it);
}
struct LinuxFlock {int16_t type,whence;int32_t pad0;int64_t start,len;int32_t pid,pad1;};
static_assert(sizeof(LinuxFlock)==32,"struct flock (x86_64)");
constexpr int16_t kF_RDLCK=0,kF_WRLCK=1,kF_UNLCK=2;
int64_t do_lock(int64_t fd,int64_t cmd,LinuxFlock* l);

File::~File() {
    if(channel){if(channel->fifo)fifo_close(*channel,status&3);else channel_close(*channel,side);}
    if(sock!=INVALID_SOCKET)closesocket(sock);
    if(listener) {
        std::deque<std::shared_ptr<File>> pending;
        {std::lock_guard<std::mutex> guard(listener->lock);listener->closed=true;pending.swap(listener->pending);}
        {std::lock_guard<std::mutex> guard(g_unix_lock);auto it=g_unix_names.find(listener->name);if(it!=g_unix_names.end() && it->second.lock()==listener)g_unix_names.erase(it);}
        pending.clear();notify_ready();
    }
    if(ofd){std::lock_guard<std::mutex> guard(g_lock_mutex);release_owner(*ofd);forget_owner(ofd.get());}
    if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);
}

#include "bionic_inotify.inc"

// ------------------------------------------------------------------ poll, select, epoll
struct LinuxTimeval {int64_t sec,usec;};
// One readiness engine for every descriptor kind: in-process objects are evaluated directly,
// Winsock sockets with WSAPoll; a blocked caller sleeps on the readiness generation, or in
// WSAPoll when sockets are involved (poll_sockets, which a readiness change ends too).
void broken_pipe(int64_t nr,bool nosignal);
uint32_t epoll_ready_bits(Epoll& e);
uint32_t file_bits(File& f) {
    switch(f.kind) {
    case Kind::channel:return f.channel->fifo?fifo_readiness(*f.channel,f.status&3):channel_readiness(*f.channel,f.side,true,false);
    case Kind::unix_socket:
        if(f.channel)return channel_readiness(*f.channel,f.side,false,true);
        if(unix_listening(f)) {
            std::lock_guard<std::mutex> guard(f.listener->lock);
            return (f.listener->pending.empty() && !f.shut_rd?0:kPOLLIN|kPOLLRDNORM)|(f.shut_rd?kPOLLRDHUP:0);
        }
        return kPOLLOUT|kPOLLWRNORM;
    case Kind::counter:return counter_readiness(*f.counter);
    case Kind::timer:return timer_readiness(*f.timer);
    case Kind::notify:return notify_readiness(*f.notify);
    case Kind::epoll:return epoll_ready_bits(*f.epoll);
    default:return kPOLLIN|kPOLLOUT|kPOLLRDNORM|kPOLLWRNORM;  // files, directories, devices: always ready (DEFAULT_POLLMASK)
    }
}
struct PollItem {int fd;uint32_t want;Slot slot;uint32_t got=0,told=0;};  // told: edge-triggered, reported already and not to be waited for
struct PollRound {std::vector<WSAPOLLFD> sockets;std::vector<size_t> which;};
// Evaluates every item once (no waiting): the number with events.
int64_t poll_evaluate(std::vector<PollItem>& items,PollRound& round) {
    round=PollRound{};int64_t ready=0;
    for(size_t i=0;i<items.size();++i) {
        auto& it=items[i];it.got=0;
        if(it.fd<0)continue;
        if(!valid(it.slot)){it.got=kPOLLNVAL;++ready;continue;}
        const uint32_t mask=it.want|kPOLLERR|kPOLLHUP;
        if(it.slot.standard>=0){it.got=(it.slot.standard==0?kPOLLIN|kPOLLRDNORM:kPOLLOUT|kPOLLWRNORM)&mask;if(it.got)++ready;continue;}
        File& f=*it.slot.file;
        if(f.kind==Kind::socket){WSAPOLLFD p{};p.fd=f.sock;p.events=POLLRDNORM|POLLWRNORM;round.sockets.push_back(p);round.which.push_back(i);continue;}
        it.got=file_bits(f)&mask;if(it.got)++ready;
    }
    if(!round.sockets.empty() && WSAPoll(round.sockets.data(),static_cast<ULONG>(round.sockets.size()),0)>0)
        for(size_t k=0;k<round.sockets.size();++k) {
            auto& it=items[round.which[k]];
            it.got=socket_bits(*it.slot.file,round.sockets[k].revents,it.want)&(it.want|kPOLLERR|kPOLLHUP|kPOLLNVAL);
            if(it.got)++ready;
        }
    return ready;
}
// Sleeps until something may have changed or the deadline passed. False: the deadline passed.
// Only what the caller waits for ends the sleep: an idle connection can always be written to.
// `empty`: the last sleep ended for something that was no event for the caller (a peer that hung
// up, which Windows always tells); the next one is a short one that does not look at the sockets.
bool poll_block(PollRound& round,const std::vector<PollItem>& items,uint64_t seen,int64_t deadline,bool& empty) {
    const int64_t now=to_ns(monotonic());
    if(deadline>=0 && now>=deadline)return false;
    if(round.sockets.empty())return wait_change(seen,deadline) || true;
    interruption_point();
    if(empty){empty=false;const int64_t soon=now+5000000;wait_change(seen,deadline<0?soon:std::min(deadline,soon));return true;}
    bool told=false;
    for(size_t k=0;k<round.sockets.size();++k) {
        const PollItem& it=items[round.which[k]];const uint32_t want=it.want&~it.told;auto& p=round.sockets[k];
        p.revents=0;p.events=static_cast<short>((want&(kPOLLIN|kPOLLRDNORM|kPOLLRDHUP)?POLLRDNORM:0)|(want&(kPOLLOUT|kPOLLWRNORM)?POLLWRNORM:0));
        told|=(it.told&(kPOLLIN|kPOLLRDNORM))!=0;
    }
    // What was told and not read yet: another thread may read it, and more may come then.
    empty=poll_sockets(round.sockets,seen,remaining_ms(deadline,told?5:socket_slice_ms()));
    return true;
}
int64_t poll_wait(std::vector<PollItem>& items,int64_t timeout_ns) {
    const int64_t deadline=deadline_after(timeout_ns);bool empty=false;
    for(;;) {
        const uint64_t seen=ready_generation();PollRound round;
        const int64_t ready=poll_evaluate(items,round);
        if(ready || timeout_ns==0)return ready;
        if(deadline>=0 && to_ns(monotonic())>=deadline)return 0;
        poll_block(round,items,seen,deadline,empty);
    }
}
struct LinuxPollfd {int32_t fd;int16_t events,revents;};
int64_t timeout_of(const LinuxTimespec* t) {
    if(!t)return -1;
    if(t->sec<0 || t->nsec<0 || t->nsec>=1000000000)return -kEINVAL-1000000;  // marker, checked by callers
    return to_ns(*t);
}
// A temporary signal mask for the call (ppoll, pselect6, epoll_pwait).
// A signal that ends the call is delivered with it; the handler's return brings the old one back.
thread_local uint64_t t_mask_before=0;thread_local bool t_mask_replaced=false;
void replace_mask(uint64_t mask){if(!t_mask_replaced){t_mask_before=t_sigmask;t_mask_replaced=true;}t_sigmask=mask&~((1ull<<8)|(1ull<<18));}
void restore_mask(){if(t_mask_replaced){t_sigmask=t_mask_before;t_mask_replaced=false;}}
struct MaskScope {
    bool active;int unwinding=std::uncaught_exceptions();
    MaskScope(const uint64_t* mask):active(mask!=nullptr){if(active)replace_mask(*mask);}
    ~MaskScope(){if(active && std::uncaught_exceptions()==unwinding)restore_mask();}
};
int64_t do_ppoll(LinuxPollfd* fds,uint64_t count,const LinuxTimespec* timeout,const uint64_t* mask) {
    if(count>kMaxFds)return -kEINVAL;
    if(count && !fds)return -kEFAULT;
    const int64_t ns=timeout_of(timeout);if(ns==-kEINVAL-1000000)return -kEINVAL;
    std::vector<PollItem> items(count);
    for(uint64_t i=0;i<count;++i){items[i].fd=fds[i].fd;items[i].want=static_cast<uint16_t>(fds[i].events);if(fds[i].fd>=0)items[i].slot=slot_of(fds[i].fd);}
    MaskScope scope(mask);
    const int64_t n=poll_wait(items,ns);
    for(uint64_t i=0;i<count;++i)fds[i].revents=static_cast<int16_t>(items[i].got);
    return n;
}
int64_t do_pselect(int64_t nfds,uint64_t* rd,uint64_t* wr,uint64_t* ex,const LinuxTimespec* timeout,const uint64_t* mask) {
    if(nfds<0 || nfds>1024*1024)return -kEINVAL;
    const int64_t ns=timeout_of(timeout);if(ns==-kEINVAL-1000000)return -kEINVAL;
    auto bit=[](const uint64_t* set,int64_t fd){return set && (set[fd/64]>>(fd%64)&1);};
    std::vector<PollItem> items;
    for(int64_t fd=0;fd<nfds;++fd) {
        const uint32_t want=(bit(rd,fd)?kPOLLIN|kPOLLRDNORM:0)|(bit(wr,fd)?kPOLLOUT|kPOLLWRNORM:0)|(bit(ex,fd)?kPOLLPRI:0);
        if(!want)continue;
        PollItem it;it.fd=static_cast<int>(fd);it.want=want;it.slot=slot_of(fd);
        if(!valid(it.slot))return -kEBADF;
        items.push_back(it);
    }
    MaskScope scope(mask);
    poll_wait(items,ns);
    for(uint64_t* set:{rd,wr,ex})if(set)std::memset(set,0,static_cast<size_t>((nfds+63)/64)*8);
    int64_t count=0;
    for(const auto& it:items) {
        // As Linux's select: errors and hang-ups make a descriptor readable and writable.
        const bool r=(it.want&kPOLLIN) && (it.got&(kPOLLIN|kPOLLHUP|kPOLLERR));
        const bool w=(it.want&kPOLLOUT) && (it.got&(kPOLLOUT|kPOLLERR));
        const bool x=(it.want&kPOLLPRI) && (it.got&kPOLLPRI);
        if(r){rd[it.fd/64]|=1ull<<(it.fd%64);++count;}
        if(w){wr[it.fd/64]|=1ull<<(it.fd%64);++count;}
        if(x){ex[it.fd/64]|=1ull<<(it.fd%64);++count;}
    }
    return count;
}
struct LinuxEpollEvent {uint32_t events;uint64_t data;} __attribute__((packed));
static_assert(sizeof(LinuxEpollEvent)==12,"struct epoll_event (x86_64, packed)");
int64_t do_epoll_create(int64_t flags) {
    if(flags&~kO_CLOEXEC)return -kEINVAL;
    auto f=std::make_shared<File>();f->kind=Kind::epoll;f->status=kO_RDWR;f->epoll=std::make_shared<Epoll>();
    return install(f,flags&kO_CLOEXEC);
}
int64_t do_epoll_ctl(int64_t epfd,int64_t op,int64_t fd,const LinuxEpollEvent* event) {
    Slot e=slot_of(epfd);if(!valid(e))return -kEBADF;
    Slot t=slot_of(fd);if(!valid(t))return -kEBADF;
    if(!e.file || e.file->kind!=Kind::epoll || epfd==fd)return -kEINVAL;
    if(t.file && (t.file->kind==Kind::file || t.file->kind==Kind::device))return -kEPERM;  // regular files cannot be polled by epoll
    if(t.file && t.file->epoll==e.file->epoll)return -kEINVAL;
    if(op!=2 && !event)return -kEFAULT;
    Epoll& ep=*e.file->epoll;std::lock_guard<std::mutex> guard(ep.lock);
    auto it=ep.interests.find(static_cast<int>(fd));
    switch(op) {
    case 1:  // EPOLL_CTL_ADD
        if(it!=ep.interests.end() && !it->second.file.expired() && it->second.file.lock()==t.file)return -kEEXIST;
        ep.interests[static_cast<int>(fd)]=Interest{static_cast<int>(fd),t.file,event->events,event->data};break;
    case 2:  // EPOLL_CTL_DEL
        if(it==ep.interests.end())return -kENOENT;
        ep.interests.erase(it);break;
    case 3:  // EPOLL_CTL_MOD
        if(it==ep.interests.end())return -kENOENT;
        if(event->events&kEPOLLEXCLUSIVE)return -kEINVAL;
        it->second.events=event->events;it->second.data=event->data;it->second.disabled=false;it->second.last=0;break;
    default:return -kEINVAL;
    }
    notify_ready();return 0;
}
// The interests of an epoll instance as poll items (standard streams have no File: a slot).
std::vector<PollItem> epoll_items(Epoll& ep,std::vector<int>& keys) {
    std::vector<PollItem> items;keys.clear();
    for(auto it=ep.interests.begin();it!=ep.interests.end();) {
        auto file=it->second.file.lock();
        Slot slot=slot_of(it->first);
        // A registration whose descriptor was closed (and not replaced by the same file) is gone.
        if((it->second.file.expired() && !(slot.standard>=0 && !slot.file)) || (file && slot.file!=file)){it=ep.interests.erase(it);continue;}
        if(!it->second.disabled) {
            PollItem p;p.fd=it->first;p.want=it->second.events&0xffff;p.want|=it->second.events&kPOLLRDHUP;p.slot=slot;
            items.push_back(p);keys.push_back(it->first);
        }
        ++it;
    }
    return items;
}
uint32_t epoll_ready_bits(Epoll& ep) {
    std::vector<int> keys;std::vector<PollItem> items;
    {std::lock_guard<std::mutex> guard(ep.lock);items=epoll_items(ep,keys);}
    PollRound round;return poll_evaluate(items,round)?kPOLLIN|kPOLLRDNORM:0;
}
std::atomic<uint64_t> g_drained{0};
uint64_t arrivals_of(const File& f) {
    if(f.channel){std::lock_guard<std::mutex> guard(f.channel->lock);return f.channel->arrivals[f.side];}
    if(f.listener){std::lock_guard<std::mutex> guard(f.listener->lock);return f.listener->arrivals;}
    if(f.counter){std::lock_guard<std::mutex> guard(f.counter->lock);return f.counter->arrivals;}
    if(f.timer){std::lock_guard<std::mutex> guard(f.timer->lock);timer_update(*f.timer);return f.timer->arrivals;}
    if(f.notify){std::lock_guard<std::mutex> guard(f.notify->queue->lock);return f.notify->queue->arrivals;}
    return 0;
}  // bumped whenever a read or write of the app's descriptors ends with EAGAIN
int64_t do_epoll_wait(int64_t epfd,LinuxEpollEvent* events,int64_t max,int64_t timeout_ns,const uint64_t* mask) {
    if(max<=0 || max>(INT32_MAX/12))return -kEINVAL;
    if(!events)return -kEFAULT;
    Slot e=slot_of(epfd);if(!valid(e))return -kEBADF;
    if(!e.file || e.file->kind!=Kind::epoll)return -kEINVAL;
    Epoll& ep=*e.file->epoll;
    MaskScope scope(mask);
    const int64_t deadline=deadline_after(timeout_ns);bool empty=false;
    for(;;) {
        const uint64_t seen=ready_generation();const uint64_t drained=g_drained.load();
        std::vector<int> keys;std::vector<PollItem> items;
        {std::lock_guard<std::mutex> guard(ep.lock);items=epoll_items(ep,keys);}
        PollRound round;poll_evaluate(items,round);
        int64_t n=0;
        {
            std::lock_guard<std::mutex> guard(ep.lock);
            for(size_t i=0;i<items.size() && n<max;++i) {
                auto it=ep.interests.find(keys[i]);if(it==ep.interests.end() || it->second.disabled)continue;
                Interest& in=it->second;const uint32_t got=items[i].got;
                if(!got){in.last=0;continue;}
                // Edge-triggered: reported again on new readiness bits, or on a new arrival (data or
                // a state change) for in-process objects; for Winsock sockets, once the app has since
                // seen EAGAIN (drained what was there), as Winsock gives no arrival events here.
                const File* file=items[i].slot.file.get();const uint64_t seq=file?arrivals_of(*file):0;
                const bool socket=file && file->kind==Kind::socket;
                if((in.events&kEPOLLET) && !(got&~in.last) && (socket?in.last_drained==drained:in.last_seq==seq)){items[i].told=got;continue;}
                in.last=got;in.last_drained=drained;in.last_seq=seq;
                events[n].events=got;events[n].data=in.data;++n;
                if(in.events&kEPOLLONESHOT)in.disabled=true;
            }
        }
        if(n || timeout_ns==0)return n;
        if(!poll_block(round,items,seen,deadline,empty))return 0;
    }
}

// ------------------------------------------------------------------ socket calls
int64_t socket_options_error(int64_t nr,const char* what,int64_t value,int64_t result){return unsupported_option(nr,what,value,result);}
int64_t do_socket(int64_t domain,int64_t type,int64_t protocol) {
    const int base=static_cast<int>(type&0xf);
    if(type&~static_cast<int64_t>(0xf|kSOCK_NONBLOCK|kSOCK_CLOEXEC))return -kEINVAL;
    const int status=kO_RDWR|((type&kSOCK_NONBLOCK)?kO_NONBLOCK:0);const bool cloexec=type&kSOCK_CLOEXEC;
    if(domain==kAF_UNIX) {
        if(base!=kSOCK_STREAM && base!=kSOCK_DGRAM && base!=kSOCK_SEQPACKET)return -kESOCKTNOSUPPORT;
        if(protocol!=0)return -kEPROTONOSUPPORT;
        return install(new_unix_end(base,status&kO_NONBLOCK),cloexec);
    }
    if(domain!=kAF_INET && domain!=kAF_INET6)return socket_options_error(41,"domain (only AF_UNIX, AF_INET, AF_INET6)",domain,-kEAFNOSUPPORT);
    if(base!=kSOCK_STREAM && base!=kSOCK_DGRAM)return socket_options_error(41,"type (only SOCK_STREAM, SOCK_DGRAM)",base,-kEPROTONOSUPPORT);
    if(protocol!=0 && !(base==kSOCK_STREAM && protocol==6) && !(base==kSOCK_DGRAM && protocol==17))
        return socket_options_error(41,"protocol",protocol,-kEPROTONOSUPPORT);
    if(!winsock())return -kENOBUFS;
    SOCKET s=WSASocketW(domain==kAF_INET?AF_INET:AF_INET6,base,base==kSOCK_STREAM?IPPROTO_TCP:IPPROTO_UDP,nullptr,0,WSA_FLAG_NO_HANDLE_INHERIT);
    if(s==INVALID_SOCKET)return -wsa_errno(WSAGetLastError());
    u_long on=1;ioctlsocket(s,FIONBIO,&on);
    if(domain==kAF_INET6){DWORD off=0;setsockopt(s,IPPROTO_IPV6,IPV6_V6ONLY,reinterpret_cast<const char*>(&off),sizeof off);}  // dual stack, as Linux
    if(base==kSOCK_DGRAM){BOOL no=FALSE;DWORD n=0;WSAIoctl(s,_WSAIOW(IOC_VENDOR,12),&no,sizeof no,nullptr,0,&n,nullptr,nullptr);}  // SIO_UDP_CONNRESET off
    auto f=std::make_shared<File>();f->kind=Kind::socket;f->sock=s;f->family=static_cast<int>(domain);f->type=base;f->protocol=base==kSOCK_STREAM?6:17;f->status=status;
    return install(f,cloexec);
}
Slot socket_slot(int64_t fd,int64_t& error) {
    Slot s=slot_of(fd);
    if(!valid(s)){error=-kEBADF;return s;}
    if(!s.file || (s.file->kind!=Kind::socket && s.file->kind!=Kind::unix_socket)){error=-kENOTSOCK;return s;}
    error=0;return s;
}
int64_t unix_connect(File& f,const void* address,uint64_t length) {
    std::string name;if(int64_t r=unix_name(address,length,name))return r;
    if(f.channel)return -kEISCONN;
    if(unix_listening(f))return -kEINVAL;
    if(name=="/dev/socket/dnsproxyd") {
        if(f.type!=kSOCK_STREAM)return -kEPROTOTYPE;
        f.channel=new_channel(kSOCK_STREAM);f.channel->dns=true;f.side=0;return 0;
    }
    const int64_t deadline=f.snd_timeout_ns>0?deadline_after(f.snd_timeout_ns):-1;
    for(;;) {
        const uint64_t seen=ready_generation();
        std::string key;if(int64_t r=unix_key(name,f.type,false,key))return r;
        std::shared_ptr<UnixListener> l;
        {std::lock_guard<std::mutex> guard(g_unix_lock);auto it=g_unix_names.find(key);if(it!=g_unix_names.end())l=it->second.lock();}
        if(!l)return -kECONNREFUSED;  // no such abstract name, or a socket file nobody holds any more
        if(l->type!=f.type)return -kEPROTOTYPE;
        if(f.type==kSOCK_DGRAM)return unsupported_option(42,"AF_UNIX datagrams to a name",0,-kECONNREFUSED);
        {
            std::lock_guard<std::mutex> guard(l->lock);
            if(l->closed || !l->listening)return -kECONNREFUSED;
            if(static_cast<int>(l->pending.size())<=l->backlog) {  // as unix_recvq_full: one more than the backlog
                auto server=new_unix_end(f.type,0);auto c=new_channel(f.type);
                server->channel=c;server->side=1;server->unix_name=name;server->peer_name=f.unix_name;
                l->pending.push_back(server);++l->arrivals;
                f.channel=c;f.side=0;f.peer_name=name;
            }
        }
        if(f.channel){notify_ready();return 0;}
        if((f.status&kO_NONBLOCK) || !wait_change(seen,deadline))return -kEAGAIN;
    }
}
// bind, listen, accept and shutdown of an AF_UNIX socket.
int64_t unix_bind(File& f,const void* address,uint64_t length) {
    std::string name;if(int64_t r=unix_name(address,length,name))return r;
    if(f.bound)return -kEINVAL;
    auto l=std::make_shared<UnixListener>();l->name=name;l->type=f.type;
    if(int64_t r=unix_key(name,f.type,true,l->name))return r;
    {
        std::lock_guard<std::mutex> guard(g_unix_lock);auto& known=g_unix_names[l->name];
        if(!known.expired())return -kEADDRINUSE;
        known=l;
    }
    f.listener=l;f.unix_name=name;f.bound=true;return 0;
}
int64_t unix_listen(File& f,int64_t backlog) {
    if(f.type==kSOCK_DGRAM)return -kEOPNOTSUPP;
    if(!f.listener || f.channel)return -kEINVAL;
    std::lock_guard<std::mutex> guard(f.listener->lock);
    f.listener->backlog=static_cast<int>(std::max<int64_t>(0,std::min<int64_t>(backlog,4096)));f.listener->listening=true;return 0;
}
std::shared_ptr<File> unix_accept(File& f,int status,int64_t& error) {
    error=0;
    if(!unix_listening(f)){error=f.type==kSOCK_DGRAM?-kEOPNOTSUPP:-kEINVAL;return nullptr;}
    const int64_t deadline=f.rcv_timeout_ns>0?deadline_after(f.rcv_timeout_ns):-1;
    for(;;) {
        const uint64_t seen=ready_generation();std::shared_ptr<File> next;bool shut;
        {std::lock_guard<std::mutex> guard(f.listener->lock);shut=f.shut_rd || f.listener->closed;
         if(!f.listener->pending.empty()){next=f.listener->pending.front();f.listener->pending.pop_front();}}
        if(next){next->status=kO_RDWR|status;notify_ready();return next;}
        if(shut){error=-kEINVAL;return nullptr;}
        if(f.status&kO_NONBLOCK){++g_drained;error=-kEAGAIN;return nullptr;}
        if(!wait_change(seen,deadline)){error=-kEAGAIN;return nullptr;}
    }
}
int64_t unix_shutdown(File& f,int64_t how) {
    if(how<0 || how>2)return -kEINVAL;
    if(f.channel) {
        std::lock_guard<std::mutex> guard(f.channel->lock);
        if(how!=1)f.channel->shut_rd[f.side]=true;
        if(how!=0)f.channel->shut_wr[f.side]=true;
        ++f.channel->arrivals[0];++f.channel->arrivals[1];
    } else if(f.listener) {  // a listener: accept ends with EINVAL
        std::lock_guard<std::mutex> guard(f.listener->lock);if(how!=1)f.shut_rd=true;++f.listener->arrivals;
    }
    notify_ready();return 0;
}
int64_t do_connect(int64_t fd,const void* address,uint64_t length) {
    int64_t error;Slot s=socket_slot(fd,error);if(error)return error;
    File& f=*s.file;
    if(f.kind==Kind::unix_socket)return unix_connect(f,address,length);
    sockaddr_storage a;int a_length;if(int64_t r=to_win_address(address,length,a,a_length))return r;
    if(f.family==kAF_INET && a.ss_family!=AF_INET)return -kEAFNOSUPPORT;
    if(f.connect_pending) {
        // As Linux: the first connect after a non-blocking one reports its outcome (0 or the
        // error), EALREADY while it is still in progress; later calls give EISCONN.
        const short got=wait_socket(f.sock,POLLWRNORM,deadline_after(0));
        if(!got)return -kEALREADY;
        f.connect_pending=false;
        int err=0;int n=sizeof err;getsockopt(f.sock,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&err),&n);
        if(err)return -wsa_errno(err);
        return (got&(POLLERR|POLLHUP)) && !(got&POLLWRNORM)?-kECONNREFUSED:0;
    }
    // A datagram socket may connect to port 0 on Linux (which address would a packet leave from); Windows refuses it.
    if(auto& port=reinterpret_cast<sockaddr_in*>(&a)->sin_port;!port && f.type==kSOCK_DGRAM)port=htons(9);
    if(::connect(f.sock,reinterpret_cast<sockaddr*>(&a),a_length)==0)return 0;
    const int e=WSAGetLastError();
    if(e!=WSAEWOULDBLOCK)return e==WSAEINVAL?-kEALREADY:-wsa_errno(e);
    if(f.status&kO_NONBLOCK){f.connect_pending=true;return -kEINPROGRESS;}
    const short got=wait_socket(f.sock,POLLWRNORM,socket_deadline(f,true));
    if(!got)return -kEINPROGRESS;  // SO_SNDTIMEO passed, as Linux reports it
    int err=0;int n=sizeof err;getsockopt(f.sock,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&err),&n);
    if(err)return -wsa_errno(err);
    if(got&(POLLERR|POLLHUP))return -kECONNREFUSED;
    return 0;
}
int64_t do_bind(int64_t fd,const void* address,uint64_t length) {
    int64_t error;Slot s=socket_slot(fd,error);if(error)return error;
    File& f=*s.file;
    if(f.kind==Kind::unix_socket)return unix_bind(f,address,length);
    sockaddr_storage a;int a_length;if(int64_t r=to_win_address(address,length,a,a_length))return r;
    // An app is not privileged: ports below 1024 need CAP_NET_BIND_SERVICE (ip_unprivileged_port_start).
    const uint16_t port=ntohs(reinterpret_cast<sockaddr_in*>(&a)->sin_port);
    if(port>0 && port<1024)return -kEACCES;
    if(::bind(f.sock,reinterpret_cast<sockaddr*>(&a),a_length)!=0)return -wsa_errno(WSAGetLastError());
    f.bound=true;return 0;
}
int64_t do_listen(int64_t fd,int64_t backlog) {
    int64_t error;Slot s=socket_slot(fd,error);if(error)return error;
    File& f=*s.file;
    if(f.kind==Kind::unix_socket)return unix_listen(f,backlog);
    if(f.type!=kSOCK_STREAM)return -kEOPNOTSUPP;
    if(!f.bound) {  // Linux binds an unbound socket to an ephemeral port
        sockaddr_storage a{};a.ss_family=static_cast<ADDRESS_FAMILY>(f.family==kAF_INET?AF_INET:AF_INET6);
        if(::bind(f.sock,reinterpret_cast<sockaddr*>(&a),f.family==kAF_INET?sizeof(sockaddr_in):sizeof(sockaddr_in6))!=0)return -wsa_errno(WSAGetLastError());
        f.bound=true;
    }
    if(::listen(f.sock,static_cast<int>(std::max<int64_t>(0,std::min<int64_t>(backlog,SOMAXCONN))))!=0)return -wsa_errno(WSAGetLastError());
    return 0;
}
int64_t do_accept(int64_t fd,void* address,uint32_t* length,int64_t flags) {
    if(flags&~static_cast<int64_t>(kSOCK_NONBLOCK|kSOCK_CLOEXEC))return -kEINVAL;
    int64_t error;Slot s=socket_slot(fd,error);if(error)return error;
    File& f=*s.file;const int status=kO_RDWR|((flags&kSOCK_NONBLOCK)?kO_NONBLOCK:0);
    if(f.kind==Kind::unix_socket) {
        int64_t failed;auto next=unix_accept(f,status&kO_NONBLOCK,failed);if(!next)return failed;
        if(length){uint8_t buffer[110];const uint32_t n=unix_address(next->peer_name,buffer);if(address)std::memcpy(address,buffer,std::min(*length,n));*length=n;}
        return install(next,flags&kSOCK_CLOEXEC);
    }
    const int64_t deadline=socket_deadline(f,false);
    for(;;) {
        sockaddr_storage a{};int a_length=sizeof a;
        SOCKET c=::accept(f.sock,reinterpret_cast<sockaddr*>(&a),&a_length);
        if(c!=INVALID_SOCKET) {
            u_long on=1;ioctlsocket(c,FIONBIO,&on);
            auto n=std::make_shared<File>();n->kind=Kind::socket;n->sock=c;n->family=f.family;n->type=kSOCK_STREAM;n->protocol=6;n->status=status;n->bound=true;
            if(length)from_win_address(reinterpret_cast<sockaddr*>(&a),a_length,address,length);
            return install(n,flags&kSOCK_CLOEXEC);
        }
        const int e=WSAGetLastError();
        if(e!=WSAEWOULDBLOCK)return e==WSAEINVAL?-kEINVAL:-wsa_errno(e);
        if(f.status&kO_NONBLOCK){++g_drained;return -kEAGAIN;}
        if(!wait_socket(f.sock,POLLRDNORM,deadline))return -kEAGAIN;
    }
}
// recv*/send* on AF_UNIX channel sockets.
int64_t unix_recv(File& f,const IoVecL* iov,size_t count,int flags,int* out_flags,std::shared_ptr<Rights>* rights=nullptr) {
    if(out_flags)*out_flags=0;
    if(!f.channel)return f.type==kSOCK_STREAM?-kENOTCONN:-kEAGAIN;
    const bool nonblocking=(f.status&kO_NONBLOCK) || (flags&kMSG_DONTWAIT);
    const int64_t deadline=f.rcv_timeout_ns>0?deadline_after(f.rcv_timeout_ns):-1;
    size_t total=0;for(size_t i=0;i<count;++i)total+=iov[i].length;
    std::string buffer(total,'\0');size_t got=0;
    for(;;) {
        const uint64_t seen=ready_generation();bool truncated=false;
        const int64_t r=channel_read_once(*f.channel,f.side,reinterpret_cast<uint8_t*>(buffer.data())+got,total-got,flags&kMSG_PEEK,truncated,rights);
        if(r>0) {
            got+=static_cast<size_t>(r);
            if(!(flags&kMSG_PEEK))notify_ready();  // room for a writer that waits
            if(rights && *rights)break;  // one message's descriptors at a time
            if(truncated && out_flags)*out_flags|=kMSG_TRUNC;
            if(!(flags&kMSG_WAITALL) || f.channel->datagram || got==total || (flags&kMSG_PEEK))break;
            continue;
        }
        if(r==0 || got)break;
        if(nonblocking){++g_drained;return -kEAGAIN;}
        if(!wait_change(seen,deadline))return -kEAGAIN;
    }
    size_t at=0;for(size_t i=0;i<count && at<got;++i){const size_t k=std::min(iov[i].length,got-at);std::memcpy(iov[i].base,buffer.data()+at,k);at+=k;}
    return static_cast<int64_t>(got);
}
int64_t unix_send(File& f,const IoVecL* iov,size_t count,int flags,int64_t nr,std::shared_ptr<Rights> rights=nullptr) {
    if(!f.channel)return f.type==kSOCK_STREAM?-kENOTCONN:-kEDESTADDRREQ;
    std::string data;for(size_t i=0;i<count;++i)data.append(static_cast<const char*>(iov[i].base),iov[i].length);
    const int64_t r=channel_write(f,*f.channel,f.side,reinterpret_cast<const uint8_t*>(data.data()),data.size(),(f.status&kO_NONBLOCK) || (flags&kMSG_DONTWAIT),
        f.snd_timeout_ns>0?deadline_after(f.snd_timeout_ns):-1,std::move(rights));
    if(r==-kEPIPE)broken_pipe(nr,flags&kMSG_NOSIGNAL);
    if(r==-kEAGAIN)++g_drained;
    return r;
}
// Ancillary data of AF_UNIX sockets: descriptors (SCM_RIGHTS), which travel as open descriptions
// (native) or as numbers of Java's tables, and the sender's credentials (this process's).
struct Rights {
    std::vector<Slot> files;
    std::vector<int> java;void (*close_java)(int)=nullptr;
    ~Rights(){if(close_java)for(int fd:java)close_java(fd);}
};
struct LinuxCmsg {uint64_t length;int32_t level,type;};
constexpr int kSCM_RIGHTS=1,kSCM_CREDENTIALS=2,kMSG_CTRUNC=8;constexpr int64_t kMSG_CMSG_CLOEXEC=0x40000000;
constexpr size_t kMaxRights=253;  // SCM_MAX_FD
void own_credentials(int32_t (&cred)[3]){cred[0]=static_cast<int32_t>(GetCurrentProcessId());cred[1]=cred[2]=static_cast<int32_t>(kAppUid);}
int64_t control_send(const LinuxMsghdr* m,std::shared_ptr<Rights>& rights) {
    const auto* base=static_cast<const uint8_t*>(m->control);
    for(uint64_t at=0;at+sizeof(LinuxCmsg)<=m->controllen;) {
        LinuxCmsg c;std::memcpy(&c,base+at,sizeof c);
        if(c.length<sizeof c || c.length>m->controllen-at)return -kEINVAL;
        const uint64_t size=c.length-sizeof c;const uint8_t* data=base+at+sizeof c;
        if(c.level!=1 /*SOL_SOCKET*/)return -kEINVAL;
        if(c.type==kSCM_RIGHTS) {
            const size_t count=static_cast<size_t>(size/4);if(!rights)rights=std::make_shared<Rights>();
            if(count+rights->files.size()>kMaxRights)return -kEINVAL;
            for(size_t i=0;i<count;++i){int32_t fd;std::memcpy(&fd,data+4*i,4);Slot s=slot_of(fd);if(!valid(s))return -kEBADF;rights->files.push_back(std::move(s));}
        } else if(c.type==kSCM_CREDENTIALS) {
            int32_t want[3],own[3];if(size!=sizeof want)return -kEINVAL;
            std::memcpy(want,data,sizeof want);own_credentials(own);if(std::memcmp(want,own,sizeof own))return -kEPERM;
        } else return -kEINVAL;
        at+=(c.length+7)&~uint64_t(7);
    }
    if(rights && rights->files.empty())rights.reset();
    return 0;
}
// Writes the received ancillary data; what does not fit is closed (MSG_CTRUNC), as Linux does.
void control_receive(File& f,LinuxMsghdr* m,int64_t flags,Rights* rights,int& out) {
    const uint64_t room=m->control?m->controllen:0;uint64_t used=0;auto* base=static_cast<uint8_t*>(m->control);
    auto space=[&](uint64_t length){return std::min<uint64_t>((length+7)&~uint64_t(7),room-used);};
    if(f.passcred) {
        int32_t cred[3];own_credentials(cred);const LinuxCmsg c{sizeof(LinuxCmsg)+sizeof cred,1,kSCM_CREDENTIALS};
        if(room>=c.length){std::memcpy(base,&c,sizeof c);std::memcpy(base+sizeof c,cred,sizeof cred);used+=space(c.length);}
        else out|=kMSG_CTRUNC;
    }
    if(rights && !rights->java.empty()){log_line("ANDRODOS_BIONIC_SYSCALL_OPTION recvmsg: descriptors sent by Java code are closed");out|=kMSG_CTRUNC;}
    if(rights && !rights->files.empty()) {
        const uint64_t fits=room-used>=sizeof(LinuxCmsg)+4?(room-used-sizeof(LinuxCmsg))/4:0;uint64_t n=0;
        for(;n<rights->files.size() && n<fits;++n) {
            const int64_t fd=install_slot(rights->files[static_cast<size_t>(n)],flags&kMSG_CMSG_CLOEXEC);if(fd<0)break;
            const int32_t v=static_cast<int32_t>(fd);std::memcpy(base+used+sizeof(LinuxCmsg)+4*n,&v,4);
        }
        if(n){const LinuxCmsg c{sizeof(LinuxCmsg)+4*n,1,kSCM_RIGHTS};std::memcpy(base+used,&c,sizeof c);used+=space(c.length);}
        if(n<rights->files.size())out|=kMSG_CTRUNC;
    }
    m->controllen=used;
}
int64_t do_sendmsg(int64_t fd,const LinuxMsghdr* m,int64_t flags,int64_t nr) {
    int64_t error;Slot s=socket_slot(fd,error);if(error)return error;
    if(!m)return -kEFAULT;
    if(m->iovlen>1024)return -kEMSGSIZE;
    File& f=*s.file;
    if(f.kind!=Kind::unix_socket && m->control && m->controllen)return unsupported_option(nr,"control messages (sendmsg)",static_cast<int64_t>(m->controllen),-kEINVAL);
    if(f.kind==Kind::unix_socket) {
        std::shared_ptr<Rights> rights;if(m->control && m->controllen){if(int64_t r=control_send(m,rights))return r;}
        if(m->name && m->namelen)return f.channel?-kEISCONN:unsupported_option(nr,"AF_UNIX datagrams to an address",0,-kEOPNOTSUPP);
        return unix_send(f,m->iov,m->iovlen,static_cast<int>(flags),nr,std::move(rights));
    }
    const int64_t r=socket_send(f,m->iov,m->iovlen,static_cast<int>(flags),m->namelen?m->name:nullptr,m->namelen);
    if(r==-kEPIPE)broken_pipe(nr,flags&kMSG_NOSIGNAL);
    if(r==-kEAGAIN)++g_drained;
    return r;
}
int64_t do_recvmsg(int64_t fd,LinuxMsghdr* m,int64_t flags) {
    int64_t error;Slot s=socket_slot(fd,error);if(error)return error;
    if(!m)return -kEFAULT;
    if(m->iovlen>1024)return -kEMSGSIZE;
    File& f=*s.file;int out=0;int64_t r;std::shared_ptr<Rights> rights;
    if(f.kind==Kind::unix_socket) {
        r=unix_recv(f,m->iov,m->iovlen,static_cast<int>(flags),&out,&rights);
        if(r>=0 && m->name){const uint16_t family=kAF_UNIX;if(m->namelen>=2)std::memcpy(m->name,&family,2);m->namelen=f.type==kSOCK_STREAM?0:2;}
    } else {
        uint32_t length=m->name?m->namelen:0;
        r=socket_recv(f,m->iov,m->iovlen,static_cast<int>(flags),m->name?m->name:nullptr,m->name?&length:nullptr,&out);
        if(r>=0 && m->name)m->namelen=length;
    }
    if(r==-kEAGAIN)++g_drained;
    if(r>=0){if(f.kind==Kind::unix_socket)control_receive(f,m,flags,rights.get(),out);else m->controllen=0;m->flags=out;}
    return r;
}
int64_t do_sendto(int64_t fd,const void* buffer,uint64_t length,int64_t flags,const void* to,uint64_t to_length,int64_t nr) {
    IoVecL v{const_cast<void*>(buffer),length};LinuxMsghdr m{};m.iov=&v;m.iovlen=1;m.name=const_cast<void*>(to);m.namelen=to?static_cast<uint32_t>(to_length):0;
    return do_sendmsg(fd,&m,flags,nr);
}
int64_t do_recvfrom(int64_t fd,void* buffer,uint64_t length,int64_t flags,void* from,uint32_t* from_length) {
    IoVecL v{buffer,length};LinuxMsghdr m{};m.iov=&v;m.iovlen=1;m.name=from;m.namelen=from&&from_length?*from_length:0;
    const int64_t r=do_recvmsg(fd,&m,flags);
    if(r>=0 && from && from_length)*from_length=m.namelen;
    return r;
}
struct LinuxMmsghdr {LinuxMsghdr hdr;uint32_t len;uint32_t pad;};
int64_t do_sendmmsg(int64_t fd,LinuxMmsghdr* v,uint64_t count,int64_t flags) {
    if(count>1024)count=1024;
    uint64_t i=0;
    for(;i<count;++i){const int64_t r=do_sendmsg(fd,&v[i].hdr,flags,307);if(r<0)return i?static_cast<int64_t>(i):r;v[i].len=static_cast<uint32_t>(r);}
    return static_cast<int64_t>(i);
}
int64_t do_recvmmsg(int64_t fd,LinuxMmsghdr* v,uint64_t count,int64_t flags,const LinuxTimespec* timeout) {
    if(timeout)return unsupported_option(299,"timeout",1,-kEINVAL);
    if(count>1024)count=1024;
    uint64_t i=0;
    for(;i<count;++i) {
        const int64_t r=do_recvmsg(fd,&v[i].hdr,i?(flags|kMSG_DONTWAIT):flags);
        if(r<0)return i?static_cast<int64_t>(i):r;
        v[i].len=static_cast<uint32_t>(r);
        if(flags&0x10000)flags|=kMSG_DONTWAIT;  // MSG_WAITFORONE
    }
    return static_cast<int64_t>(i);
}
int64_t do_shutdown(int64_t fd,int64_t how) {
    int64_t error;Slot s=socket_slot(fd,error);if(error)return error;
    if(how<0 || how>2)return -kEINVAL;
    File& f=*s.file;
    if(f.kind==Kind::unix_socket)return unix_shutdown(f,how);
    if(::shutdown(f.sock,static_cast<int>(how))!=0)return -wsa_errno(WSAGetLastError());
    if(how!=0)f.shut_wr=true;
    return 0;
}
int64_t do_socketpair(int64_t domain,int64_t type,int64_t protocol,int* out) {
    const int base=static_cast<int>(type&0xf);
    if(type&~static_cast<int64_t>(0xf|kSOCK_NONBLOCK|kSOCK_CLOEXEC))return -kEINVAL;
    if(domain!=kAF_UNIX)return domain==kAF_INET || domain==kAF_INET6?-kEOPNOTSUPP:-kEAFNOSUPPORT;
    if(base!=kSOCK_STREAM && base!=kSOCK_DGRAM && base!=kSOCK_SEQPACKET)return -kESOCKTNOSUPPORT;
    if(protocol!=0)return -kEPROTONOSUPPORT;
    if(!out)return -kEFAULT;
    const int status=(type&kSOCK_NONBLOCK)?kO_NONBLOCK:0;
    auto c=new_channel(base);auto a=new_unix_end(base,status),b=new_unix_end(base,status);
    a->channel=c;a->side=0;b->channel=c;b->side=1;
    const int64_t x=install(a,type&kSOCK_CLOEXEC);if(x<0)return x;
    const int64_t y=install(b,type&kSOCK_CLOEXEC);if(y<0){std::lock_guard<std::mutex> g(g_files_lock);g_fds[x]=Slot{};return y;}
    out[0]=static_cast<int>(x);out[1]=static_cast<int>(y);return 0;
}
int64_t do_name(int64_t fd,void* address,uint32_t* length,bool peer) {
    int64_t error;Slot s=socket_slot(fd,error);if(error)return error;
    if(!length)return -kEFAULT;
    File& f=*s.file;
    if(f.kind==Kind::unix_socket) {
        if(peer && !f.channel)return -kENOTCONN;
        uint8_t buffer[110];const uint32_t size=unix_address(peer?f.peer_name:f.unix_name,buffer);
        if(address)std::memcpy(address,buffer,std::min<size_t>(*length,size));
        *length=static_cast<uint32_t>(size);return 0;
    }
    sockaddr_storage a{};int a_length=sizeof a;
    const int r=peer?getpeername(f.sock,reinterpret_cast<sockaddr*>(&a),&a_length):getsockname(f.sock,reinterpret_cast<sockaddr*>(&a),&a_length);
    if(r!=0) {
        const int e=WSAGetLastError();
        if(!peer && e==WSAEINVAL) {  // not bound yet: Linux reports the wildcard address and port 0
            a.ss_family=static_cast<ADDRESS_FAMILY>(f.family==kAF_INET?AF_INET:AF_INET6);a_length=f.family==kAF_INET?sizeof(sockaddr_in):sizeof(sockaddr_in6);
        } else return e==WSAENOTCONN?-kENOTCONN:-wsa_errno(e);
    }
    from_win_address(reinterpret_cast<sockaddr*>(&a),a_length,address,length);return 0;
}
// Socket options: Linux (level, name) to Winsock; the values are ints unless noted.
struct OptionMap {int level,name,win_level,win_name;};
constexpr int kSOL_SOCKET=1,kIPPROTO_IP=0,kIPPROTO_TCP=6,kIPPROTO_IPV6=41;
const OptionMap kOptions[]={
    {kSOL_SOCKET,6,SOL_SOCKET,SO_BROADCAST},{kSOL_SOCKET,7,SOL_SOCKET,SO_SNDBUF},{kSOL_SOCKET,8,SOL_SOCKET,SO_RCVBUF},
    {kSOL_SOCKET,9,SOL_SOCKET,SO_KEEPALIVE},{kSOL_SOCKET,10,SOL_SOCKET,SO_OOBINLINE},{kSOL_SOCKET,5,SOL_SOCKET,SO_DONTROUTE},
    {kIPPROTO_TCP,1,IPPROTO_TCP,TCP_NODELAY},{kIPPROTO_TCP,4,IPPROTO_TCP,3 /*TCP_KEEPALIVE: idle seconds*/},
    {kIPPROTO_TCP,5,IPPROTO_TCP,17 /*TCP_KEEPINTVL*/},{kIPPROTO_TCP,6,IPPROTO_TCP,16 /*TCP_KEEPCNT*/},
    {kIPPROTO_IP,1,IPPROTO_IP,IP_TOS},{kIPPROTO_IP,2,IPPROTO_IP,IP_TTL},{kIPPROTO_IP,32,IPPROTO_IP,IP_MULTICAST_IF},
    {kIPPROTO_IP,33,IPPROTO_IP,IP_MULTICAST_TTL},{kIPPROTO_IP,34,IPPROTO_IP,IP_MULTICAST_LOOP},{kIPPROTO_IP,35,IPPROTO_IP,IP_ADD_MEMBERSHIP},
    {kIPPROTO_IP,36,IPPROTO_IP,IP_DROP_MEMBERSHIP},
    {kIPPROTO_IPV6,26,IPPROTO_IPV6,IPV6_V6ONLY},{kIPPROTO_IPV6,16,IPPROTO_IPV6,IPV6_UNICAST_HOPS},{kIPPROTO_IPV6,17,IPPROTO_IPV6,IPV6_MULTICAST_IF},
    {kIPPROTO_IPV6,18,IPPROTO_IPV6,IPV6_MULTICAST_HOPS},{kIPPROTO_IPV6,19,IPPROTO_IPV6,IPV6_MULTICAST_LOOP},{kIPPROTO_IPV6,20,IPPROTO_IPV6,IPV6_ADD_MEMBERSHIP},
    {kIPPROTO_IPV6,21,IPPROTO_IPV6,IPV6_DROP_MEMBERSHIP},
};
const OptionMap* option_of(int64_t level,int64_t name){for(const auto& o:kOptions)if(o.level==level && o.name==name)return &o;return nullptr;}
int64_t put_int(void* value,uint32_t* length,int v) {
    if(!length || !value)return -kEFAULT;
    const uint32_t n=std::min<uint32_t>(*length,4);std::memcpy(value,&v,n);*length=n;return 0;
}
int64_t set_option(File& f,int64_t level,int64_t name,const void* value,uint64_t length) {
    if(!value && length)return -kEFAULT;
    int v=0;if(length>=4)std::memcpy(&v,value,4);
    if(level==kSOL_SOCKET) {
        switch(name) {
        case 2:if(length<4)return -kEINVAL;f.reuseaddr=v!=0;  // SO_REUSEADDR: Winsock binds streams as Linux with it by default; datagram sockets share a port with it on both
            if(f.kind==Kind::socket && f.type==kSOCK_DGRAM){const BOOL on=v!=0;setsockopt(f.sock,SOL_SOCKET,SO_REUSEADDR,reinterpret_cast<const char*>(&on),sizeof on);}
            return 0;
        case 15:if(length<4)return -kEINVAL;f.reuseport=v!=0;return 0;  // SO_REUSEPORT: recorded
        case 20:case 21: {  // SO_RCVTIMEO, SO_SNDTIMEO: a struct timeval
            if(length<16)return -kEINVAL;
            LinuxTimeval t;std::memcpy(&t,value,16);if(t.usec<0 || t.usec>=1000000)return -kEDOM;
            (name==20?f.rcv_timeout_ns:f.snd_timeout_ns)=t.sec*1000000000LL+t.usec*1000;return 0;
        }
        case 13: {  // SO_LINGER: struct linger {int onoff, linger}
            if(length<8)return -kEINVAL;
            int l[2];std::memcpy(l,value,8);if(f.kind==Kind::unix_socket){f.linger[0]=l[0]?1:0;f.linger[1]=l[1];return 0;}  // recorded: a close never waits here
            LINGER w{static_cast<u_short>(l[0]?1:0),static_cast<u_short>(std::min(l[1],65535))};
            return setsockopt(f.sock,SOL_SOCKET,SO_LINGER,reinterpret_cast<const char*>(&w),sizeof w)==0?0:-wsa_errno(WSAGetLastError());
        }
        default:break;
        }
    }
    if(f.kind==Kind::unix_socket) {
        if(level==kSOL_SOCKET && (name==7 || name==8 || name==9 || name==32 /*SO_SNDBUFFORCE*/ || name==33))return 0;  // buffers are fixed in process
        if(level==kSOL_SOCKET && name==16){if(length<4)return -kEINVAL;f.passcred=v!=0;return 0;}  // SO_PASSCRED
        return unsupported_option(54,"AF_UNIX option",level*1000+name,level==kSOL_SOCKET?-kENOPROTOOPT:-kEOPNOTSUPP);
    }
    // IP_MULTICAST_ALL, IPV6_MULTICAST_ALL: a socket hears only the groups it joined, which is what 0 asks for; Windows has no other way.
    if((level==kIPPROTO_IP && name==49) || (level==kIPPROTO_IPV6 && name==29))return length<4?-kEINVAL:v?-kENOPROTOOPT:0;
    const OptionMap* o=option_of(level,name);
    if(!o)return unsupported_option(54,"option (level*1000+name)",level*1000+name,-kENOPROTOOPT);
    const char* data=static_cast<const char*>(value);int win_length=static_cast<int>(length);
    if(level==kIPPROTO_IP && (name==33 || name==34) && length>=1 && length<4) {  // IP_MULTICAST_TTL and IP_MULTICAST_LOOP: Linux takes one byte too
        v=*static_cast<const unsigned char*>(value);data=reinterpret_cast<const char*>(&v);win_length=4;
    } else if(length<4)return -kEINVAL;
    if(level==kSOL_SOCKET && (name==7 || name==8)){v=std::max(v,0);data=reinterpret_cast<const char*>(&v);win_length=4;}
    return setsockopt(f.sock,o->win_level,o->win_name,data,win_length)==0?0:-wsa_errno(WSAGetLastError());
}
int64_t do_setsockopt(int64_t fd,int64_t level,int64_t name,const void* value,uint64_t length) {
    int64_t error;Slot s=socket_slot(fd,error);return error?error:set_option(*s.file,level,name,value,length);
}
int64_t get_option(File& f,int64_t level,int64_t name,void* value,uint32_t* length) {
    if(!length)return -kEFAULT;
    if(level==kSOL_SOCKET) {
        switch(name) {
        case 3:return put_int(value,length,f.type);                       // SO_TYPE
        case 39:return put_int(value,length,f.family);                    // SO_DOMAIN
        case 38:return put_int(value,length,f.kind==Kind::socket?f.protocol:0);  // SO_PROTOCOL
        case 2:return put_int(value,length,f.reuseaddr);
        case 15:return put_int(value,length,f.reuseport);
        case 30:  // SO_ACCEPTCONN
            if(f.kind==Kind::unix_socket)return put_int(value,length,unix_listening(f)?1:0);
            {BOOL b=FALSE;int n=sizeof b;getsockopt(f.sock,SOL_SOCKET,SO_ACCEPTCONN,reinterpret_cast<char*>(&b),&n);return put_int(value,length,b?1:0);}
        case 4: {  // SO_ERROR (read and cleared)
            if(f.kind==Kind::unix_socket)return put_int(value,length,0);
            int e=0;int n=sizeof e;getsockopt(f.sock,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&e),&n);
            return put_int(value,length,e?static_cast<int>(wsa_errno(e)):0);
        }
        case 20:case 21: {
            if(!value)return -kEFAULT;
            const int64_t ns=name==20?f.rcv_timeout_ns:f.snd_timeout_ns;LinuxTimeval t{ns/1000000000,(ns%1000000000)/1000};
            const uint32_t n=std::min<uint32_t>(*length,16);std::memcpy(value,&t,n);*length=n;return 0;
        }
        case 17: {  // SO_PEERCRED (AF_UNIX): this process, the app's uid
            if(f.kind!=Kind::unix_socket)return -kENOPROTOOPT;
            if(!value)return -kEFAULT;
            int32_t cred[3];own_credentials(cred);
            const uint32_t n=std::min<uint32_t>(*length,12);std::memcpy(value,cred,n);*length=n;return 0;
        }
        case 13: {
            LINGER w{};int n=sizeof w;
            if(f.kind==Kind::unix_socket){w.l_onoff=static_cast<u_short>(f.linger[0]);w.l_linger=static_cast<u_short>(f.linger[1]);}
            else if(getsockopt(f.sock,SOL_SOCKET,SO_LINGER,reinterpret_cast<char*>(&w),&n)!=0)return -wsa_errno(WSAGetLastError());
            int l[2]={w.l_onoff?1:0,w.l_linger};if(!value)return -kEFAULT;const uint32_t k=std::min<uint32_t>(*length,8);std::memcpy(value,l,k);*length=k;return 0;
        }
        default:break;
        }
    }
    if(f.kind==Kind::unix_socket) {
        if(level==kSOL_SOCKET && (name==7 || name==8))return put_int(value,length,static_cast<int>(f.channel?f.channel->capacity:212992));
        if(level==kSOL_SOCKET && name==16)return put_int(value,length,f.passcred?1:0);
        return unsupported_option(55,"AF_UNIX option",level*1000+name,level==kSOL_SOCKET?-kENOPROTOOPT:-kEOPNOTSUPP);
    }
    if((level==kIPPROTO_IP && name==49) || (level==kIPPROTO_IPV6 && name==29))return put_int(value,length,0);
    const OptionMap* o=option_of(level,name);
    if(!o)return unsupported_option(55,"option (level*1000+name)",level*1000+name,-kENOPROTOOPT);
    int v=0;int n=sizeof v;
    if(getsockopt(f.sock,o->win_level,o->win_name,reinterpret_cast<char*>(&v),&n)!=0)return -wsa_errno(WSAGetLastError());
    if(n==1)v=static_cast<unsigned char>(v);  // some IP options are single bytes on Windows
    if(level==kSOL_SOCKET && (name==9 || name==6 || name==10))v=v?1:0;
    if(level==kIPPROTO_TCP && name==1)v=v?1:0;
    return put_int(value,length,v);
}
int64_t do_getsockopt(int64_t fd,int64_t level,int64_t name,void* value,uint32_t* length) {
    int64_t error;Slot s=socket_slot(fd,error);return error?error:get_option(*s.file,level,name,value,length);
}

// ------------------------------------------------------------------ record locks (fcntl)
int64_t do_lock(int64_t fd,int64_t cmd,LinuxFlock* l) {
    if(!l)return -kEFAULT;
    Slot s=slot_of(fd);if(!valid(s))return -kEBADF;
    if(!s.file || s.file->kind!=Kind::file)return unsupported_option(72,"record lock on a descriptor that is not a file, cmd",cmd,-kEINVAL);
    File& f=*s.file;
    const bool ofd=cmd>=36,get=cmd==5 || cmd==36,wait=cmd==7 || cmd==38;
    const int16_t type=l->type;
    if(type!=kF_RDLCK && type!=kF_WRLCK && type!=kF_UNLCK)return -kEINVAL;
    if(ofd && l->pid!=0)return -kEINVAL;
    int64_t base=0;
    switch(l->whence) {
    case 0:break;
    case 1:{std::lock_guard<std::mutex> guard(f.position);LARGE_INTEGER zero{},at{};SetFilePointerEx(f.handle,zero,&at,FILE_CURRENT);base=at.QuadPart;break;}
    case 2:{LARGE_INTEGER size{};if(!GetFileSizeEx(f.handle,&size))return -linux_error(GetLastError());base=size.QuadPart;break;}
    default:return -kEINVAL;
    }
    const int64_t start=base+l->start;
    uint64_t begin,end;
    if(l->len>0){if(start<0)return -kEINVAL;begin=static_cast<uint64_t>(start);end=begin+static_cast<uint64_t>(l->len);if(end<begin)return -kEOVERFLOW;}
    else if(l->len==0){if(start<0)return -kEINVAL;begin=static_cast<uint64_t>(start);end=kLockEnd;}
    else{if(start+l->len<0)return -kEINVAL;begin=static_cast<uint64_t>(start+l->len);end=static_cast<uint64_t>(start);}
    if(f.lock_id.empty()) {
        BY_HANDLE_FILE_INFORMATION i{};if(!GetFileInformationByHandle(f.handle,&i))return -linux_error(GetLastError());
        char id[64];std::snprintf(id,sizeof id,"%08lx:%08lx%08lx",i.dwVolumeSerialNumber,i.nFileIndexHigh,i.nFileIndexLow);f.lock_id=id;
    }
    const int access=f.status&kO_ACCMODE;
    const DWORD handle_access=access==kO_WRONLY?GENERIC_WRITE:GENERIC_READ;
    auto reopen=[&](){return ReOpenFile(f.handle,handle_access,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,0);};
    std::unique_lock<std::mutex> lock(g_lock_mutex);
    LockOwner* me=nullptr;
    if(ofd)me=f.ofd.get();
    else{auto it=g_posix_locks.find(f.lock_id);if(it!=g_posix_locks.end())me=it->second.get();}
    if(get) {
        if(type==kF_UNLCK)return -kEINVAL;
        // Another owner in this process.
        auto range=g_lock_owners.equal_range(f.lock_id);
        for(auto it=range.first;it!=range.second;++it) {
            LockOwner* o=it->second;if(o==me)continue;
            for(const auto& r:o->ranges)if(r.start<end && begin<r.end && (type==kF_WRLCK || r.type==1)) {
                l->type=r.type?kF_WRLCK:kF_RDLCK;l->whence=0;l->start=static_cast<int64_t>(r.start);l->len=r.end==kLockEnd?0:static_cast<int64_t>(r.end-r.start);
                l->pid=o->posix?static_cast<int32_t>(GetCurrentProcessId()):-1;return 0;
            }
        }
        // Another process: a probe lock on a handle of our own (only where this process holds
        // nothing in the range, since our own locks would answer the probe).
        bool ours=false;for(auto it=range.first;it!=range.second;++it)for(const auto& r:it->second->ranges)ours|=r.start<end && begin<r.end;
        if(!ours) {
            HANDLE probe=reopen();
            if(probe!=INVALID_HANDLE_VALUE) {
                const LockRange want{begin,end,type==kF_WRLCK?1:0};
                if(win_lock(probe,want))win_unlock(probe,want);
                else {
                    const LockRange shared{begin,end,0};const bool shared_ok=type==kF_WRLCK && win_lock(probe,shared);
                    if(shared_ok)win_unlock(probe,shared);
                    CloseHandle(probe);
                    l->type=shared_ok?kF_RDLCK:kF_WRLCK;l->whence=0;l->start=static_cast<int64_t>(begin);l->len=end==kLockEnd?0:static_cast<int64_t>(end-begin);
                    l->pid=-1;  // the owner is in another process: its pid is not known here
                    return 0;
                }
                CloseHandle(probe);
            }
        }
        l->type=kF_UNLCK;return 0;
    }
    if(type==kF_RDLCK && access==kO_WRONLY)return -kEBADF;
    if(type==kF_WRLCK && access==0)return -kEBADF;
    if(!me) {
        if(type==kF_UNLCK)return 0;
        auto owner=std::make_unique<LockOwner>();owner->posix=!ofd;owner->id=f.lock_id;owner->handle=reopen();
        if(owner->handle==INVALID_HANDLE_VALUE)return -linux_error(GetLastError());
        me=owner.get();g_lock_owners.emplace(f.lock_id,me);
        if(ofd)f.ofd=std::move(owner);else g_posix_locks[f.lock_id]=std::move(owner);
    }
    int64_t r;
    for(;;) {
        r=lock_apply(*me,begin,end,type==kF_UNLCK?-1:(type==kF_WRLCK?1:0));
        if(r!=-kEAGAIN || !wait)break;
        // F_SETLKW: woken by any unlock in this process; owners in other processes are polled.
        g_lock_cv.wait_for(lock,std::chrono::milliseconds(10));
    }
    if(me->ranges.empty() && !ofd) {
        release_owner(*me);forget_owner(me);g_posix_locks.erase(f.lock_id);
    }
    return r;
}

// ------------------------------------------------------------------ system properties
// "/dev/__properties__": the property area the original libc maps
// (bionic/libc/system_properties, android-16.0.0_r1). A regular file at that
// path (not a directory) makes libc take its single-area form
// (ContextsPreSplit); prop_area::map_fd_ro checks it (owner and group root,
// no group or other write, at least a header), maps it read-only and shared
// and checks its magic and version. The area is laid out here as
// prop_area::add lays it out on a device (prop_area.h: the 128-byte header,
// the root node and the dirty-backup area, then trie nodes and prop_info
// records in allocation order, offsets from the data start), from the table
// the Java side reads (system_properties.hpp). Read-only properties: serial =
// value length << 24. Before this, native code read every property as ""
// (WhatsApp's libfbbuild aborts on an empty ro.build.version.sdk: matrix run
// 49421392555). An app sets nothing: there is no property service.
namespace property_area_layout {
constexpr uint32_t kMagic=0x504f5250,kVersion=0xfc6ed0ab;  // PROP_AREA_MAGIC, PROP_AREA_VERSION
constexpr size_t kHeader=128;   // bytes_used, serial, magic, version, reserved[28]
constexpr size_t kNode=20;      // prop_trie_node: namelen, prop, left, right, children; then the name
constexpr size_t kInfo=96;      // prop_info: serial, value[PROP_VALUE_MAX]; then the name
constexpr size_t kValueMax=92;  // PROP_VALUE_MAX
}
struct PropertyAreaBuilder {
    std::vector<uint8_t> data;  // prop_area::data_
    uint32_t get(size_t at) const {uint32_t v;std::memcpy(&v,data.data()+at,4);return v;}
    void put(size_t at,uint32_t v){std::memcpy(data.data()+at,&v,4);}
    uint32_t allocate(size_t size){const uint32_t at=static_cast<uint32_t>(data.size());data.resize(data.size()+((size+3)&~size_t{3}),0);return at;}
    uint32_t node(const char* name,uint32_t length) {
        const uint32_t at=allocate(property_area_layout::kNode+length+1);put(at,length);
        std::memcpy(data.data()+at+property_area_layout::kNode,name,length);return at;
    }
    static int compare(const char* one,uint32_t one_length,const char* two,uint32_t two_length) {  // cmp_prop_name
        return one_length<two_length?-1:one_length>two_length?1:std::strncmp(one,two,one_length);
    }
    uint32_t sibling(uint32_t current,const char* name,uint32_t length) {  // find_prop_trie_node, allocating
        for(;;) {
            const int r=compare(name,length,reinterpret_cast<const char*>(data.data()+current+property_area_layout::kNode),get(current));
            if(r==0)return current;
            const size_t link=current+(r<0?8:12);  // left, right
            if(!get(link)){const uint32_t made=node(name,length);put(link,made);return made;}
            current=get(link);
        }
    }
    void add(const char* name,const char* value) {  // prop_area::add (find_property, allocating)
        const size_t name_length=std::strlen(name),value_length=std::strlen(value);
        if(!name_length || value_length>=property_area_layout::kValueMax)return;
        uint32_t current=0;const char* rest=name;
        for(;;) {
            const char* dot=std::strchr(rest,'.');
            const uint32_t length=static_cast<uint32_t>(dot?dot-rest:std::strlen(rest));
            if(!length)return;
            uint32_t children=get(current+16);
            if(!children){children=node(rest,length);put(current+16,children);}
            current=sibling(children,rest,length);
            if(!dot)break;
            rest=dot+1;
        }
        if(get(current+4))return;
        const uint32_t info=allocate(property_area_layout::kInfo+name_length+1);
        put(info,static_cast<uint32_t>(value_length)<<24);
        std::memcpy(data.data()+info+4,value,value_length);
        std::memcpy(data.data()+info+property_area_layout::kInfo,name,name_length);
        put(current+4,info);
    }
};
struct PropertyArea {HANDLE section=nullptr;uint64_t size=0;std::vector<uint8_t> bytes;};
const PropertyArea& property_area() {
    static const PropertyArea& area=*[]{
        PropertyAreaBuilder b;
        b.data.resize(property_area_layout::kNode+property_area_layout::kValueMax,0);  // the root node, the dirty-backup area
        for(const auto& property:androdos::kSystemProperties)b.add(property.name,androdos::system_property_value(property,adr_arm32::active()?androdos::AppAbi::arm32:adr_arm64::active()?androdos::AppAbi::arm64:androdos::AppAbi::x86_64));
        auto* a=new PropertyArea;
        a->bytes.assign(property_area_layout::kHeader,0);
        a->bytes.insert(a->bytes.end(),b.data.begin(),b.data.end());
        // init counts each property it adds. Zero means none was ever set: bionic's CachedProperty
        // (the time zone of localtime) then does not look for its property.
        const uint32_t header[4]={static_cast<uint32_t>(b.data.size()),static_cast<uint32_t>(androdos::kSystemPropertyCount),property_area_layout::kMagic,property_area_layout::kVersion};
        std::memcpy(a->bytes.data(),header,sizeof header);
        a->bytes.resize(round_up(a->bytes.size(),kPage),0);a->size=a->bytes.size();
        a->section=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,static_cast<DWORD>(a->size),nullptr);
        if(a->section) {
            void* view=MapViewOfFile(a->section,FILE_MAP_WRITE,0,0,static_cast<size_t>(a->size));
            if(view){std::memcpy(view,a->bytes.data(),a->bytes.size());UnmapViewOfFile(view);}
            else{CloseHandle(a->section);a->section=nullptr;}
        }
        return a;
    }();
    return area;
}
void fill_property_area_stat(LinuxStat* out) {  // a regular file of root's, 0444, as on a device
    std::memset(out,0,sizeof *out);out->mode=0100444;out->uid=0;out->gid=0;out->nlink=1;out->blksize=4096;
    out->size=static_cast<int64_t>(property_area().size);out->blocks=static_cast<int64_t>(property_area().size/512);
    out->dev=0x11;out->ino=2;
}

// ------------------------------------------------------------------ devices
// /dev/null, /dev/zero, /dev/urandom and /dev/random (the getrandom source);
// /dev/__properties__ (above); the /proc files of the app process (guest_proc.cpp),
// whose text is made when they are opened.
constexpr int kPropertyDevice=4,kProcDevice=5;
int device_of(const char* path) {
    if(!path)return 0;
    if(!std::strcmp(path,"/dev/null"))return 1;
    if(!std::strcmp(path,"/dev/zero"))return 2;
    if(!std::strcmp(path,"/dev/urandom") || !std::strcmp(path,"/dev/random"))return 3;
    if(!std::strcmp(path,"/dev/__properties__"))return kPropertyDevice;
    if(adr_proc::made(path) && adr_proc::text(path,nullptr))return kProcDevice;
    return 0;
}
void fill_proc_stat(LinuxStat* out) {  // a regular file of no size, 0444, as procfs reports it
    std::memset(out,0,sizeof *out);out->mode=0100444;out->uid=kAppUid;out->gid=kAppUid;out->nlink=1;out->blksize=1024;out->dev=0x5;out->ino=3;
    out->atime=out->mtime=out->ctime=realtime();
}
int64_t device_rw(File& f,void* buffer,size_t count,bool write,const int64_t* offset) {
    if(f.device==kProcDevice) {
        if(write)return -kEBADF;  // opened read-only
        std::lock_guard<std::mutex> guard(f.position);
        const uint64_t at=offset?static_cast<uint64_t>(*offset):f.device_offset;
        const size_t n=at>=f.text.size()?0:std::min<size_t>(count,f.text.size()-static_cast<size_t>(at));
        if(n)std::memcpy(buffer,f.text.data()+at,n);
        if(!offset)f.device_offset=at+n;
        return static_cast<int64_t>(n);
    }
    if(f.device==kPropertyDevice) {
        if(write)return -kEBADF;  // opened read-only
        const auto& area=property_area();std::lock_guard<std::mutex> guard(f.position);
        const uint64_t at=offset?static_cast<uint64_t>(*offset):f.device_offset;
        const size_t n=at>=area.bytes.size()?0:std::min<size_t>(count,area.bytes.size()-static_cast<size_t>(at));
        if(n)std::memcpy(buffer,area.bytes.data()+at,n);
        if(!offset)f.device_offset=at+n;
        return static_cast<int64_t>(n);
    }
    if(write)return static_cast<int64_t>(count);
    if(f.device==1)return 0;
    if(f.device==2){std::memset(buffer,0,count);return static_cast<int64_t>(count);}
    auto* p=static_cast<uint8_t*>(buffer);
    for(size_t i=0;i<count;){unsigned v=0;if(rand_s(&v))return i?static_cast<int64_t>(i):-kEIO;const size_t k=std::min<size_t>(4,count-i);std::memcpy(p+i,&v,k);i+=k;}
    return static_cast<int64_t>(count);
}

// ------------------------------------------------------------------ futex
struct FutexScope {FutexScope(uint32_t* address);~FutexScope();};  // where this thread waits, for a signal's sender
// FUTEX_WAIT/WAKE (with the private flag, bitset forms and absolute timeouts) over
// WaitOnAddress/WakeByAddress*. Waking returns 0 (Windows does not count woken waiters;
// bionic does not use the count).
int64_t futex(uint32_t* address,int64_t op,uint32_t value,const LinuxTimespec* timeout,uint32_t* address2,uint32_t value3) {
    const int64_t cmd=op&0x7f;const bool realtime_clock=op&256;
    if(!address)return -kEFAULT;
    switch(cmd) {
    case 0:case 9: {  // FUTEX_WAIT, FUTEX_WAIT_BITSET
        if(cmd==9 && value3==0)return -kEINVAL;
        DWORD ms=INFINITE;
        if(timeout) {
            if(timeout->nsec<0 || timeout->nsec>=1000000000)return -kEINVAL;
            int64_t remaining=to_ns(*timeout);
            if(cmd==9){LinuxTimespec now=realtime_clock?realtime():monotonic();remaining-=to_ns(now);}  // absolute
            if(remaining<=0)return -kETIMEDOUT;
            const int64_t m=(remaining+999999)/1000000;ms=m>=static_cast<int64_t>(INFINITE)?INFINITE-1:static_cast<DWORD>(m);
        }
        uint32_t expected=value;
        if(__atomic_load_n(address,__ATOMIC_SEQ_CST)!=expected)return -kEAGAIN;
        // A signal ends the wait as a wake-up without a reason, which every futex user must expect:
        // whether a real one came at the same time cannot be told, and it must not be lost.
        FutexScope scope(address);
        if(signal_waiting())return 0;
        if(!WaitOnAddress(address,&expected,sizeof expected,ms))return GetLastError()==ERROR_TIMEOUT?-kETIMEDOUT:-kEINTR;
        return 0;
    }
    case 1:case 10:  // FUTEX_WAKE, FUTEX_WAKE_BITSET
        if(cmd==10 && value3==0)return -kEINVAL;
        if(value>=0x7fffffffu)WakeByAddressAll(address);
        else for(uint32_t i=0;i<value;++i)WakeByAddressSingle(address);
        return 0;
    case 5: {  // FUTEX_WAKE_OP (Qt's QSemaphore, OsmAnd's core: matrix run 49421392555)
        // As the kernel (futex_atomic_op_inuser, futex_wake_op): *address2 = old OP oparg
        // atomically, wake up to value waiters on address, then, when old CMP cmparg, up to
        // val2 (the timeout argument's value) waiters on address2.
        if(!address2)return -kEFAULT;
        const uint32_t kind=(value3>>28)&7,compare=(value3>>24)&15;
        int32_t oparg=static_cast<int32_t>(((value3>>12)&0xfff)<<20)>>20;
        const int32_t cmparg=static_cast<int32_t>((value3&0xfff)<<20)>>20;
        if(value3&(8u<<28))oparg=static_cast<int32_t>(1u<<(static_cast<uint32_t>(oparg)&31));  // FUTEX_OP_OPARG_SHIFT
        if(kind>4 || compare>5)return -kENOSYS;
        uint32_t old=__atomic_load_n(address2,__ATOMIC_RELAXED),next=0;
        do {
            const uint32_t a=static_cast<uint32_t>(oparg);
            next=kind==0?a:kind==1?old+a:kind==2?(old|a):kind==3?(old&~a):(old^a);  // SET, ADD, OR, ANDN, XOR
        } while(!__atomic_compare_exchange_n(address2,&old,next,false,__ATOMIC_SEQ_CST,__ATOMIC_RELAXED));
        if(value>=0x7fffffffu)WakeByAddressAll(address);
        else for(uint32_t i=0;i<value;++i)WakeByAddressSingle(address);
        const int32_t was=static_cast<int32_t>(old);
        const bool hit=compare==0?was==cmparg:compare==1?was!=cmparg:compare==2?was<cmparg:compare==3?was<=cmparg:compare==4?was>cmparg:was>=cmparg;
        const uint32_t value2=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(timeout));
        if(hit) {
            if(value2>=0x7fffffffu)WakeByAddressAll(address2);
            else for(uint32_t i=0;i<value2;++i)WakeByAddressSingle(address2);
        }
        return 0;
    }
    default:{char what[32];std::snprintf(what,sizeof what,"op=%lld",cmd);return unimplemented(202,what);}
    }
}

// ------------------------------------------------------------------ clone
// The TEB's DeallocationStack (x64 layout): the bottom of the thread's stack reservation, which
// GetCurrentThreadStackLimits, SetThreadStackGuarantee and the kernel's stack guard handling
// read with StackBase and StackLimit. A fiber switch changes the three together.
ULONG_PTR& teb_deallocation_stack(){return *reinterpret_cast<ULONG_PTR*>(reinterpret_cast<char*>(NtCurrentTeb())+0x1478);}
struct CloneStart {uint64_t child_rsp,resume;void* tls;int* child_tid;uint64_t flags;HANDLE ready;};
constexpr uint64_t kCLONE_VM=0x100,kCLONE_FS=0x200,kCLONE_FILES=0x400,kCLONE_SIGHAND=0x800,kCLONE_THREAD=0x10000,kCLONE_SETTLS=0x80000,
    kCLONE_PARENT_SETTID=0x100000,kCLONE_CHILD_CLEARTID=0x200000,kCLONE_CHILD_SETTID=0x1000000,kCLONE_VFORK=0x4000;
void forget_waiter(int tid);
void end_target();
std::atomic<void (*)()> g_thread_end{nullptr};
// Before the thread leaves the stack ART knows it on.
void end_thread() {if(void (*const end)()=g_thread_end.load(std::memory_order_acquire))end();}
[[noreturn]] void finish_child(void* raw) {
    auto* record=static_cast<ThreadRecord*>(raw);
    // Back on this thread's own Windows stack: restore its bounds before anything else, for this
    // stack still grows by its guard page, and Windows takes that page for a fault while the bounds
    // are another stack's. Then release the bionic stack (if the thread asked to unmap it) and tell
    // joiners (CLONE_CHILD_CLEARTID).
    auto* tib=reinterpret_cast<NT_TIB*>(NtCurrentTeb());
    tib->StackBase=reinterpret_cast<void*>(record->stack_base);tib->StackLimit=reinterpret_cast<void*>(record->stack_limit);
    teb_deallocation_stack()=record->deallocation_stack;
    end_target();
    forget_waiter(static_cast<int>(GetCurrentThreadId()));
    // As the kernel's CLONE_CHILD_CLEARTID: a tid field inside memory the thread just unmapped
    // is not written (bionic's detached threads also turn it off with set_tid_address(NULL)).
    const auto tid=reinterpret_cast<uintptr_t>(record->clear_tid);
    if(record->clear_tid && !(record->deferred_unmap && tid>=record->deferred_unmap && tid<record->deferred_unmap+record->deferred_size)) {
        __atomic_store_n(record->clear_tid,0,__ATOMIC_SEQ_CST);WakeByAddressAll(record->clear_tid);
    }
    if(record->deferred_unmap) {
        std::lock_guard<std::mutex> guard(g_memory_lock);
        auto it=region_of(record->deferred_unmap);
        if(it!=g_regions.end() && it->first==record->deferred_unmap && it->second.size<=round_up(record->deferred_size,kPage)) {
            VirtualFree(reinterpret_cast<void*>(it->first),0,MEM_RELEASE);g_regions.erase(it);
        } else VirtualFree(reinterpret_cast<void*>(record->deferred_unmap),round_up(record->deferred_size,kPage),MEM_DECOMMIT);
    }

    const int status=record->exit_status;t_record=nullptr;set_thread_pointer(nullptr);delete record;
    ExitThread(static_cast<DWORD>(status));
}
DWORD WINAPI child_main(void* raw) {
    CloneStart start=*static_cast<CloneStart*>(raw);delete static_cast<CloneStart*>(raw);
    auto* record=new ThreadRecord;t_record=record;
    auto* tib=reinterpret_cast<NT_TIB*>(NtCurrentTeb());
    record->stack_base=reinterpret_cast<ULONG_PTR>(tib->StackBase);record->stack_limit=reinterpret_cast<ULONG_PTR>(tib->StackLimit);
    record->deallocation_stack=teb_deallocation_stack();
    if(start.flags&kCLONE_SETTLS)set_thread_pointer(start.tls);
    init_thread_tls_slot();
    const int tid=static_cast<int>(GetCurrentThreadId());
    if(start.flags&kCLONE_CHILD_SETTID)__atomic_store_n(start.child_tid,tid,__ATOMIC_SEQ_CST);
    if(start.flags&kCLONE_CHILD_CLEARTID)record->clear_tid=start.child_tid;
    // The child runs on the stack bionic allocated for it: tell Windows its bounds (the
    // reservation that holds it), as fibers do, so stack checks and exception dispatch accept it.
    // DeallocationStack is the mapping's bottom; StackLimit stays a few pages above it, as on a
    // Windows stack, so SetThreadStackGuarantee can place its guard pages inside the mapping
    // (ART asks for 32 KiB of exception headroom when such a thread attaches to the VM; below
    // the mapping there is nothing to commit, and the guarantee failed with
    // ERROR_INVALID_ADDRESS). The pages below StackLimit stay bionic's committed stack; once
    // guard pages are there, reaching them moves StackLimit down as on a Windows stack.
    {
        std::lock_guard<std::mutex> guard(g_memory_lock);
        auto it=region_of(start.child_rsp-1);
        if(it!=g_regions.end()) {
            const uintptr_t base=it->first,top=it->first+it->second.size;
            const uintptr_t room=std::min<uintptr_t>(48*1024,(top-base)/4)&~static_cast<uintptr_t>(kPage-1);
            record->stack_limit=reinterpret_cast<ULONG_PTR>(tib->StackLimit);  // it may have grown since
            teb_deallocation_stack()=base;
            tib->StackLimit=reinterpret_cast<void*>(base+room);tib->StackBase=reinterpret_cast<void*>(top);
        }
    }
    SetEvent(start.ready);
    adr_bionic_enter_child(start.child_rsp,start.resume,&record->windows_rsp);
    return 0;
}
int64_t do_clone(uint64_t flags,uint64_t child_stack,int* parent_tid,int* child_tid,void* tls,uint64_t resume) {
    const uint64_t thread_flags=kCLONE_VM|kCLONE_FS|kCLONE_FILES|kCLONE_SIGHAND|kCLONE_THREAD;
    if((flags&thread_flags)!=thread_flags || (flags&kCLONE_VFORK) || !child_stack) {
        char what[48];std::snprintf(what,sizeof what,"flags=0x%llx (only threads)",flags);return unimplemented(56,what);
    }
    auto* start=new CloneStart{child_stack,resume,tls,child_tid,flags,CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    HANDLE ready=start->ready;DWORD tid=0;
    HANDLE thread=CreateThread(nullptr,256*1024,child_main,start,CREATE_SUSPENDED|STACK_SIZE_PARAM_IS_A_RESERVATION,&tid);
    if(!thread){CloseHandle(ready);delete start;return -kEAGAIN;}
    if(flags&kCLONE_PARENT_SETTID)__atomic_store_n(parent_tid,static_cast<int>(tid),__ATOMIC_SEQ_CST);
    ResumeThread(thread);
    WaitForSingleObject(ready,INFINITE);CloseHandle(ready);CloseHandle(thread);
    return static_cast<int64_t>(tid);
}

// ------------------------------------------------------------------ signals
// Delivery to the app's handlers (sigaction), as the Linux kernel does it:
//  - Synchronous faults in ELF code (an access violation, an illegal or privileged instruction,
//    an integer or floating-point trap, a breakpoint, a misaligned access) whose signal has a
//    handler installed and not blocked: the vectored handler builds the kernel's rt_sigframe
//    (return address = sa_restorer, ucontext with every register, the FXSAVE state and the
//    signal mask, siginfo with si_code and si_addr as Linux sets them) on the thread's stack
//    below the red zone, or on its sigaltstack with SA_ONSTACK, and resumes the thread in the
//    handler. The handler may return (bionic's __restore_rt calls rt_sigreturn, which restores
//    the ucontext, changes included) or leave with siglongjmp. Faults outside ELF code, and
//    signals with no handler, go on to the other handlers (ART's, the engine's) unchanged.
//  - Signals a thread sends itself (raise, tgkill/tkill to its own thread, kill of its own
//    process): queued, and delivered when the system call ends (at once, or when it unblocks
//    the signal), with the ucontext of the system call's return. Default actions end the
//    process (128+N, logged) or are ignored, as Linux's defaults. SIGPIPE starts ignored, as in
//    every Android app process (inherited from the zygote).
//  - Signals to other threads of the process: "signals to another thread" below.
const char* signal_name(int64_t s) {
    static const char* names[]={"0","SIGHUP","SIGINT","SIGQUIT","SIGILL","SIGTRAP","SIGABRT","SIGBUS","SIGFPE","SIGKILL","SIGUSR1","SIGSEGV",
        "SIGUSR2","SIGPIPE","SIGALRM","SIGTERM","SIGSTKFLT","SIGCHLD","SIGCONT","SIGSTOP","SIGTSTP","SIGTTIN","SIGTTOU","SIGURG","SIGXCPU",
        "SIGXFSZ","SIGVTALRM","SIGPROF","SIGWINCH","SIGIO","SIGPWR","SIGSYS"};
    return s>=0 && s<32?names[s]:"SIGRT";
}
constexpr uint64_t kSA_SIGINFO=4,kSA_ONSTACK=0x08000000,kSA_NODEFER=0x40000000,kSA_RESETHAND=0x80000000ULL;
constexpr int kSS_ONSTACK=1,kSS_DISABLE=2;
uint64_t sigbit(int64_t sig){return 1ull<<(sig-1);}
struct LinuxSiginfo {int32_t signo,error,code,pad;union {uint64_t addr;struct {int32_t pid;uint32_t uid;} kill;uint8_t raw[112];} u;};
static_assert(sizeof(LinuxSiginfo)==128,"siginfo_t");
struct LinuxSigcontext {uint64_t r8,r9,r10,r11,r12,r13,r14,r15,rdi,rsi,rbp,rbx,rdx,rax,rcx,rsp,rip,eflags;uint16_t cs,gs,fs,ss;
    uint64_t err,trapno,oldmask,cr2,fpstate,reserved[8];};
static_assert(sizeof(LinuxSigcontext)==256,"struct sigcontext (x86_64)");
struct LinuxUcontext {uint64_t flags,link;LinuxStackT stack;LinuxSigcontext mc;uint64_t sigmask;};
static_assert(sizeof(LinuxUcontext)==304,"the kernel's struct ucontext (x86_64)");
thread_local uint64_t t_pending=0,t_from_other=0;thread_local int32_t t_pending_code[65];thread_local int32_t t_pending_pid[65];
std::atomic<uint32_t> g_delivered{0};
bool default_ignored(int64_t sig){return sig==17 || sig==18 || sig==23 || sig==28;}  // SIGCHLD, SIGCONT, SIGURG, SIGWINCH
// Where the app's native code was: the addresses on this thread's stack that follow a call
// instruction in an app library, the newest first (its frames need no unwind data for this;
// some may be left over from earlier calls).
void log_callers() {
    MEMORY_BASIC_INFORMATION m{};auto* at=reinterpret_cast<const uint64_t*>(__builtin_frame_address(0));
    if(!VirtualQuery(at,&m,sizeof m))return;
    const auto* end=reinterpret_cast<const uint64_t*>(static_cast<const char*>(m.BaseAddress)+m.RegionSize);
    int left=24;
    for(int looked=0;at<end && left && looked<8192;++at,++looked) {
        const uint64_t value=*at;char name[160];
        if(value<0x10000 || !adr_proc::code_name(value-1,name,sizeof name))continue;
        MEMORY_BASIC_INFORMATION code{};
        if(!VirtualQuery(reinterpret_cast<const void*>(value-8),&code,sizeof code) || !(code.Protect&(PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE)) ||
           value-reinterpret_cast<uint64_t>(code.BaseAddress)>=code.RegionSize)continue;
        const auto* c=reinterpret_cast<const uint8_t*>(value);
        const bool call=c[-5]==0xe8 || (c[-2]==0xff && (c[-1]&0x38)==0x10) || (c[-3]==0xff && (c[-2]&0x38)==0x10) || (c[-6]==0xff && (c[-5]&0x38)==0x10) || (c[-7]==0xff && (c[-6]&0x38)==0x10);
        if(call){logf("ANDRODOS_BIONIC_CALLER %s",name);--left;}
    }
}
void log_arm64_backtrace(const adr_arm64::State& s);  // bionic_arm64.inc
void log_arm32_backtrace(const adr_arm32::State& s);  // bionic_arm32.inc
[[noreturn]] void default_fatal(int64_t sig,const char* how) {
    logf("ANDRODOS_BIONIC_SIGNAL fatal signal %lld (%s) %s: the process ends",static_cast<long long>(sig),signal_name(sig),how);
    if(adr_arm64::active())log_arm64_backtrace(adr_arm64::state());else if(adr_arm32::active())log_arm32_backtrace(adr_arm32::state());else log_callers();
    TerminateProcess(GetCurrentProcess(),static_cast<UINT>(128+sig));for(;;)Sleep(INFINITE);
}
KernelSigaction action_of(int64_t sig){std::lock_guard<std::mutex> guard(g_signal_lock);return g_actions[sig];}
// The mask while a handler runs, and SA_RESETHAND.
uint64_t enter_handler(int64_t sig,const KernelSigaction& a) {
    const uint64_t old=t_mask_replaced?t_mask_before:t_sigmask;t_mask_replaced=false;
    t_sigmask|=(a.mask|((a.flags&kSA_NODEFER)?0:sigbit(sig)))&~(sigbit(9)|sigbit(19));
    if(a.flags&kSA_RESETHAND){std::lock_guard<std::mutex> guard(g_signal_lock);g_actions[sig].handler=0;g_actions[sig].flags&=~kSA_SIGINFO;}
    return old;
}
bool on_altstack(uint64_t sp){return !(t_altstack.flags&kSS_DISABLE) && sp>t_altstack.sp && sp<=t_altstack.sp+t_altstack.size;}
LinuxStackT altstack_state(uint64_t sp){LinuxStackT s=t_altstack;if(!(s.flags&kSS_DISABLE) && on_altstack(sp))s.flags=kSS_ONSTACK;return s;}
void log_delivery(int64_t sig,int32_t code,const char* how) {
    const uint32_t n=++g_delivered;
    if(n<=16 || n%1000==0)logf("ANDRODOS_BIONIC_SIGNAL delivered %s code=%d to the app's handler (%s) count=%u",signal_name(sig),code,how,n);
}
// A synchronous fault as Linux reports it: the signal, si_code, si_addr, trapno and err.
struct FaultSignal {int sig=0;int32_t code=0;uint64_t addr=0,trapno=0,err=0,cr2=0;bool after_insn=false,sent=false,avx=false;};
FaultSignal fault_signal(const EXCEPTION_RECORD& r,const CONTEXT& c) {
    FaultSignal s;const uint64_t pc=c.Rip;
    switch(r.ExceptionCode) {
    case EXCEPTION_ACCESS_VIOLATION: {
        const uint64_t kind=r.NumberParameters>0?r.ExceptionInformation[0]:0,a=r.NumberParameters>1?r.ExceptionInformation[1]:0;
        s.sig=11;
        if(a==~0ULL){s.code=0x80;s.trapno=13;break;}  // a general protection fault (non-canonical address): SI_KERNEL, si_addr 0
        if(g_memory_lock.try_lock()) {  // a file mapping's pages past the end of the file: SIGBUS, BUS_ADRERR
            auto it=region_of(a);const bool beyond=it!=g_regions.end() && it->second.view && it->second.beyond_eof && a>=it->second.beyond_eof;
            g_memory_lock.unlock();
            if(beyond){s.sig=7;s.code=2;s.addr=a;s.cr2=a;s.trapno=14;s.err=4|(kind==1?2:0);break;}
        }
        MEMORY_BASIC_INFORMATION m{};const bool known=VirtualQuery(reinterpret_cast<void*>(a),&m,sizeof m)!=0;
        bool mapped=known && m.State==MEM_COMMIT;
        if(known && m.State==MEM_RESERVE && g_memory_lock.try_lock()){mapped=region_of(a)!=g_regions.end();g_memory_lock.unlock();}  // PROT_NONE pages of a mapping
        s.code=mapped?2:1;  // SEGV_ACCERR, SEGV_MAPERR
        s.addr=a;s.cr2=a;s.trapno=14;s.err=(mapped?1:0)|(kind==1?2:0)|4|(kind==8?16:0);
        break;
    }
    case EXCEPTION_IN_PAGE_ERROR:s.sig=7;s.code=2;s.addr=r.NumberParameters>1?r.ExceptionInformation[1]:0;s.trapno=14;s.cr2=s.addr;break;  // BUS_ADRERR
    case EXCEPTION_DATATYPE_MISALIGNMENT:s.sig=7;s.code=1;s.addr=pc;s.trapno=17;break;  // BUS_ADRALN
    case EXCEPTION_ILLEGAL_INSTRUCTION:s.sig=4;s.code=2;s.addr=pc;s.trapno=6;break;     // ILL_ILLOPN (#UD)
    case EXCEPTION_PRIV_INSTRUCTION:s.sig=11;s.code=0x80;s.trapno=13;break;             // #GP in user mode: SIGSEGV, SI_KERNEL
    case EXCEPTION_INT_DIVIDE_BY_ZERO:case EXCEPTION_INT_OVERFLOW:s.sig=8;s.code=1;s.addr=pc;s.trapno=0;break;  // #DE: FPE_INTDIV
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:s.sig=8;s.code=3;s.addr=pc;s.trapno=16;break;
    case EXCEPTION_FLT_OVERFLOW:s.sig=8;s.code=4;s.addr=pc;s.trapno=16;break;
    case EXCEPTION_FLT_UNDERFLOW:s.sig=8;s.code=5;s.addr=pc;s.trapno=16;break;
    case EXCEPTION_FLT_INEXACT_RESULT:s.sig=8;s.code=6;s.addr=pc;s.trapno=16;break;
    case EXCEPTION_FLT_INVALID_OPERATION:case EXCEPTION_FLT_DENORMAL_OPERAND:case EXCEPTION_FLT_STACK_CHECK:s.sig=8;s.code=7;s.addr=pc;s.trapno=16;break;
    case 0xC00002B5:case 0xC00002B4: {  // STATUS_FLOAT_MULTIPLE_TRAPS/FAULTS (SSE): from MXCSR, as the kernel's #XM handler
        const uint32_t mx=c.MxCsr;const uint32_t raised=mx&0x3f&~((mx>>7)&0x3f);
        s.sig=8;s.addr=pc;s.trapno=19;
        s.code=(raised&1)?7:(raised&4)?3:(raised&8)?4:(raised&16)?5:(raised&32)?6:(raised&2)?7:0;
        break;
    }
    case EXCEPTION_BREAKPOINT:s.sig=5;s.code=0x80;s.trapno=3;s.after_insn=reinterpret_cast<const uint8_t*>(pc)[0]==0xcc;break;  // int3: SIGTRAP, after the instruction
    case EXCEPTION_STACK_OVERFLOW:s.sig=11;s.code=1;s.addr=r.NumberParameters>1?r.ExceptionInformation[1]:c.Rsp;s.cr2=s.addr;s.trapno=14;s.err=6;break;
    default:break;
    }
    return s;
}
void fill_mcontext(LinuxSigcontext& m,const CONTEXT& c) {
    m.r8=c.R8;m.r9=c.R9;m.r10=c.R10;m.r11=c.R11;m.r12=c.R12;m.r13=c.R13;m.r14=c.R14;m.r15=c.R15;m.rdi=c.Rdi;m.rsi=c.Rsi;m.rbp=c.Rbp;m.rbx=c.Rbx;
    m.rdx=c.Rdx;m.rax=c.Rax;m.rcx=c.Rcx;m.rsp=c.Rsp;m.rip=c.Rip;m.eflags=c.EFlags;m.cs=0x33;m.ss=0x2b;
}
// The vectored handler's part: a fault in ELF code with a handler installed becomes a signal
// frame. The handler runs inside Windows' exception dispatch, whose frames (and the CONTEXT it
// will continue from) lie just below the faulting rsp, where Linux puts the signal frame: so it
// only records the fault (thread-local) and continues the thread at a trampoline with rsp below
// the frame's place; the dispatcher's frames are dead by then, and the trampoline writes the
// frame (adr_bionic_fill_signal_frame) and enters the app's handler on it.
constexpr uint32_t kXstateMagic=0x46505853,kXstateSize=512+64+256;
struct PendingFault {CONTEXT context;FaultSignal signal;KernelSigaction action;bool altstack;uint64_t frame,fp;};
thread_local PendingFault t_fault;
extern "C" void adr_bionic_signal_trampoline();
LONG deliver_fault(EXCEPTION_POINTERS* info) {
    CONTEXT& c=*info->ContextRecord;
    if(!in_code(c.Rip))return EXCEPTION_CONTINUE_SEARCH;
    const FaultSignal s=fault_signal(*info->ExceptionRecord,c);
    if(!s.sig)return EXCEPTION_CONTINUE_SEARCH;
    KernelSigaction a=action_of(s.sig);
    // No handler, an ignored or blocked synchronous signal: Linux ends the process; here the
    // fault goes on to the process's other handlers, as before.
    if(a.handler<=1 || (t_sigmask&sigbit(s.sig)))return EXCEPTION_CONTINUE_SEARCH;
    const bool altstack=(a.flags&kSA_ONSTACK) && !(t_altstack.flags&kSS_DISABLE) && !on_altstack(c.Rsp);
    if(info->ExceptionRecord->ExceptionCode==EXCEPTION_STACK_OVERFLOW && !altstack)return EXCEPTION_CONTINUE_SEARCH;
    const uint64_t top=altstack?t_altstack.sp+t_altstack.size:c.Rsp-128;
    const uint64_t fp=(top-512)&~63ULL;
    const uint64_t frame=((fp-sizeof(LinuxSiginfo)-sizeof(LinuxUcontext)-8)&~15ULL)-8;  // rsp at the handler's entry: 8 mod 16
    PendingFault& p=t_fault;
    p.context=c;p.signal=s;p.action=a;p.altstack=altstack;p.frame=frame;p.fp=fp;
    c.Rsp=frame-72;  // 16-aligned; [frame-72, frame) is the trampoline's, the frame above it
    c.Rip=reinterpret_cast<uint64_t>(&adr_bionic_signal_trampoline);
    c.EFlags&=~0x400u;  // DF clear, as at any function entry
    return EXCEPTION_CONTINUE_EXECUTION;
}
// Called by the trampoline on the thread's own stack: writes the rt_sigframe (FXSAVE state,
// ucontext, siginfo, return address sa_restorer) and, below it, what the trampoline loads.
extern "C" void adr_bionic_fill_signal_frame() {
    PendingFault& p=t_fault;const CONTEXT& c=p.context;const FaultSignal& s=p.signal;
    const uint64_t frame=p.frame,fp=p.fp;
    auto* uc=reinterpret_cast<LinuxUcontext*>(frame+8);auto* si=reinterpret_cast<LinuxSiginfo*>(frame+8+sizeof(LinuxUcontext));
    std::memcpy(reinterpret_cast<void*>(fp),&c.FltSave,512);std::memset(reinterpret_cast<uint8_t*>(fp)+464,0,48);  // no xstate magic: the legacy FXSAVE layout
    std::memset(uc,0,sizeof *uc);std::memset(si,0,sizeof *si);
    uc->flags=6;uc->stack=altstack_state(c.Rsp);fill_mcontext(uc->mc,c);
    if(s.after_insn)uc->mc.rip+=1;
    if(s.avx) {  // the upper halves of ymm0-15 lie above the FXSAVE area, as XSAVE writes them (redirect)
        auto* sw=reinterpret_cast<uint32_t*>(fp+464);
        sw[0]=kXstateMagic;sw[1]=kXstateSize+4;sw[2]=7;sw[3]=0;sw[4]=kXstateSize;*reinterpret_cast<uint32_t*>(fp+kXstateSize)=0x46505845;
        uc->flags|=1;  // UC_FP_XSTATE
    }
    uc->mc.err=s.err;uc->mc.trapno=s.trapno;uc->mc.cr2=s.cr2;uc->mc.fpstate=fp;
    uc->sigmask=enter_handler(s.sig,p.action);uc->mc.oldmask=uc->sigmask;
    si->signo=s.sig;si->code=s.code;
    if(s.sent){si->u.kill.pid=static_cast<int32_t>(GetCurrentProcessId());si->u.kill.uid=kAppUid;}else si->u.addr=s.addr;
    *reinterpret_cast<uint64_t*>(frame)=p.action.restorer;
    auto* load=reinterpret_cast<uint64_t*>(frame-32);
    load[0]=p.action.handler;load[1]=static_cast<uint64_t>(s.sig);load[2]=reinterpret_cast<uint64_t>(si);load[3]=reinterpret_cast<uint64_t>(uc);
    log_delivery(s.sig,s.code,s.sent?"from another thread":p.altstack?"fault, sigaltstack":"fault");
}
asm(R"(
    .text
    .globl adr_bionic_signal_trampoline
    .p2align 4
adr_bionic_signal_trampoline:
    subq $32, %rsp
    callq adr_bionic_fill_signal_frame
    addq $32, %rsp
    movq 40(%rsp), %r11
    movq 48(%rsp), %rdi
    movq 56(%rsp), %rsi
    movq 64(%rsp), %rdx
    leaq 72(%rsp), %rsp
    xorl %eax, %eax
    jmpq *%r11
)");
// A self-directed signal: queued for delivery when the system call ends. 0, or what the call returns.
int64_t send_self(int64_t nr,int64_t sig,int32_t code) {
    if(sig==0)return 0;
    if(sig<1 || sig>64)return -kEINVAL;
    const KernelSigaction a=action_of(sig);
    if(a.handler==1 || (a.handler==0 && default_ignored(sig)))return 0;
    if(a.handler==0 && !(t_sigmask&sigbit(sig))) {
        char how[64];std::snprintf(how,sizeof how,"raised by app native code (%s)",syscall_name(nr));default_fatal(sig,how);
    }
    t_pending|=sigbit(sig);t_from_other&=~sigbit(sig);t_pending_code[sig]=code;t_pending_pid[sig]=static_cast<int32_t>(GetCurrentProcessId());
    return 0;
}
// A write to a pipe or socket whose reader is gone: SIGPIPE to the thread (unless MSG_NOSIGNAL).
void broken_pipe(int64_t nr,bool nosignal){if(!nosignal)send_self(nr,13,-6);}
// ---- signals a thread waits for (rt_sigtimedwait), and POSIX timers
// bionic's timer_create(SIGEV_THREAD) starts a thread that waits for signal 32 with
// rt_sigtimedwait and asks for a kernel timer that sends it that signal. The expirations are
// counted from the clock when the thread looks (struct Timer, as timerfd); a signal another thread
// sends to one that waits for it (timer_delete's pthread_kill) is queued.
struct PosixTimer {int tid=0,signo=0;uint64_t value=0;int32_t overrun=0;std::atomic<bool> deleted{false};Timer timer;};
void timer_signal_thread(std::shared_ptr<PosixTimer> t,int32_t id);  // bionic_arm64.inc
std::mutex g_waited_lock;
std::map<int32_t,std::shared_ptr<PosixTimer>> g_posix_timers;  // by the kernel's timer id
struct SentSignal {int tid;LinuxSiginfo info;};
std::deque<SentSignal> g_sent_signals;
std::map<int,uint64_t> g_waited_signals;                       // thread -> the signals it has waited for
constexpr int64_t kTimerSignal=32;  // bionic's reserved TIMER_SIGNAL: never one with a handler
// True: queued for a thread that takes it with rt_sigtimedwait.
bool send_to_waiter(int tid,int64_t sig,int32_t code) {
    {
        std::lock_guard<std::mutex> guard(g_waited_lock);
        const auto waited=g_waited_signals.find(tid);
        if(sig!=kTimerSignal && (waited==g_waited_signals.end() || !(waited->second&sigbit(sig))))return false;
        SentSignal sent{tid,{}};sent.info.signo=static_cast<int32_t>(sig);sent.info.code=code;
        sent.info.u.kill.pid=static_cast<int32_t>(GetCurrentProcessId());sent.info.u.kill.uid=kAppUid;
        g_sent_signals.push_back(sent);
    }
    notify_ready();return true;
}
void forget_waiter(int tid) {
    std::lock_guard<std::mutex> guard(g_waited_lock);
    if(!g_waited_signals.erase(tid))return;
    g_sent_signals.erase(std::remove_if(g_sent_signals.begin(),g_sent_signals.end(),[&](const SentSignal& s){return s.tid==tid;}),g_sent_signals.end());
}
void take_sent();
int64_t do_sigtimedwait(uint64_t set,LinuxSiginfo* info,const LinuxTimespec* timeout) {
    const int64_t ns=timeout_of(timeout);if(ns==-kEINVAL-1000000)return -kEINVAL;
    const int64_t deadline=deadline_after(ns);const int self=static_cast<int>(GetCurrentThreadId());
    LinuxSiginfo got{};
    for(;;) {
        const uint64_t seen=ready_generation();
        take_sent();
        if(const uint64_t own=t_pending&set) {  // a signal the thread sent itself while it was blocked
            const int64_t sig=__builtin_ctzll(own)+1;t_pending&=~sigbit(sig);
            got.signo=static_cast<int32_t>(sig);got.code=t_pending_code[sig];got.u.kill.pid=t_pending_pid[sig];got.u.kill.uid=kAppUid;
        } else {
            std::lock_guard<std::mutex> guard(g_waited_lock);g_waited_signals[self]|=set;
            for(auto it=g_sent_signals.begin();it!=g_sent_signals.end();++it)if(it->tid==self && (set&sigbit(it->info.signo))){got=it->info;g_sent_signals.erase(it);break;}
            if(!got.signo)for(auto& entry:g_posix_timers) {
                PosixTimer& t=*entry.second;if(t.tid!=self || !(set&sigbit(t.signo)))continue;
                std::lock_guard<std::mutex> timer_guard(t.timer.lock);timer_update(t.timer);if(!t.timer.pending)continue;
                t.overrun=static_cast<int32_t>(std::min<uint64_t>(t.timer.pending-1,INT32_MAX));t.timer.pending=0;
                got.signo=t.signo;got.code=-2;  // SI_TIMER: _tid, _overrun, _sigval
                std::memcpy(got.u.raw,&entry.first,4);std::memcpy(got.u.raw+4,&t.overrun,4);std::memcpy(got.u.raw+8,&t.value,8);break;
            }
        }
        if(got.signo){if(info)*info=got;return got.signo;}
        if(ns==0 || (deadline>=0 && to_ns(monotonic())>=deadline))return -kEAGAIN;
        wait_change(seen,deadline);
    }
}
struct LinuxSigevent {uint64_t value;int32_t signo,notify,tid,pad[11];};
int64_t do_timer_create(int64_t clock,const LinuxSigevent* event,int32_t* id) {
    if(clock!=0 && clock!=1 && clock!=7 && clock!=8 && clock!=9)return unsupported_option(222,"clock",clock,-kEINVAL);
    if(!id)return -kEFAULT;
    // Told to a thread that waits (SIGEV_THREAD_ID) or to nobody (SIGEV_NONE). SIGEV_SIGNAL goes to
    // any thread of the process that does not block the signal: for translated code a thread of its own.
    const bool own_thread=event && event->notify==0 && (adr_arm64::active() || adr_arm32::active());
    if(!event || (event->notify!=1 && event->notify!=4 && !own_thread))return unimplemented(222,"SIGEV_SIGNAL");
    if(event->notify!=1 && (event->signo<1 || event->signo>64 || (event->notify==4 && event->tid<=0)))return -kEINVAL;
    auto t=std::make_shared<PosixTimer>();t->timer.clock=clock==8?0:clock==9?7:static_cast<int>(clock);
    if(event->notify!=1){t->tid=own_thread?0:event->tid;t->signo=event->signo;t->value=event->value;}
    t->timer.wake=CreateThreadpoolTimer(timer_wakes,&t->timer,nullptr);
    if(!t->timer.wake)return -kEAGAIN;
    std::lock_guard<std::mutex> guard(g_waited_lock);
    int32_t free_id=0;while(g_posix_timers.count(free_id))++free_id;
    g_posix_timers[free_id]=t;*id=free_id;
    if(own_thread)std::thread(timer_signal_thread,t,free_id).detach();
    return 0;
}
std::shared_ptr<PosixTimer> posix_timer(int64_t id,bool remove=false) {
    std::lock_guard<std::mutex> guard(g_waited_lock);const auto it=g_posix_timers.find(static_cast<int32_t>(id));
    if(it==g_posix_timers.end())return nullptr;
    auto t=it->second;if(remove){t->deleted=true;g_posix_timers.erase(it);}return t;
}
// timerfd_settime, timer_settime: flags bit 0 is an absolute time; value null only reads.
int64_t timer_program(Timer& timer,int64_t flags,const LinuxItimerspec* value,LinuxItimerspec* current) {
    if(value)for(const auto* v:{&value->interval,&value->value})if(v->sec<0 || v->nsec<0 || v->nsec>=1000000000)return -kEINVAL;
    std::lock_guard<std::mutex> guard(timer.lock);timer_update(timer);
    LinuxItimerspec before{};
    if(timer.next){const int64_t left=std::max<int64_t>(timer.next-clock_ns(timer.clock),1);before.value={left/1000000000,left%1000000000};}
    before.interval={timer.interval/1000000000,timer.interval%1000000000};
    if(value) {
        const int64_t start=to_ns(value->value);
        timer.interval=to_ns(value->interval);timer.pending=0;
        timer.next=start==0?0:(flags&1)?std::max<int64_t>(start,1):clock_ns(timer.clock)+start;
        timer_arm(timer);++timer.arrivals;notify_ready();
    }
    if(current)*current=before;
    return 0;
}
extern "C" void adr_bionic_call_handler(uint64_t handler,int64_t sig,void* info,void* uc,uint64_t stack_top) __attribute__((sysv_abi));
asm(R"(
    .text
    .globl adr_bionic_call_handler
    .p2align 4
adr_bionic_call_handler:
    pushq %rbp
    movq %rsp, %rbp
    testq %r8, %r8
    jz 1f
    movq %r8, %rsp
1:  andq $-16, %rsp
    movq %rdi, %rax
    movq %rsi, %rdi
    movq %rdx, %rsi
    movq %rcx, %rdx
    callq *%rax
    movq %rbp, %rsp
    popq %rbp
    ret
)");

#include "bionic_signals.inc"
// ------------------------------------------------------------------ the dispatcher
LONG CALLBACK vectored_handler(EXCEPTION_POINTERS* info) {
    if(own_code_fault(info)==EXCEPTION_CONTINUE_EXECUTION)return EXCEPTION_CONTINUE_EXECUTION;
    if(adr_arm64::redirect_execution(info))return EXCEPTION_CONTINUE_EXECUTION;
    const LONG r=fs_safety_net(info);
    return r==EXCEPTION_CONTINUE_EXECUTION?r:deliver_fault(info);
}
struct SyscallFrame {uint64_t r15,r14,r13,r12,rbx;int64_t nr;uint64_t resume;int64_t r9,r8,r10,rdx,rsi,rdi;uint64_t rbp,ret;};
template<class T> T* ptr(int64_t v){return reinterpret_cast<T*>(v);}
thread_local uint64_t t_guest_sp=0;  // arm64 code (bionic_arm64.inc): the caller's stack pointer is the guest's
uint64_t user_rsp_of(SyscallFrame* f){return t_guest_sp?t_guest_sp:reinterpret_cast<uint64_t>(&f->ret)+8+128;}
void deliver_pending(SyscallFrame* f,int64_t result) {
    while(uint64_t ready=t_pending&~t_sigmask) {
        const int64_t sig=__builtin_ctzll(ready)+1;t_pending&=~sigbit(sig);
        const KernelSigaction a=action_of(sig);
        if(a.handler==1 || (a.handler==0 && default_ignored(sig)))continue;
        if(a.handler==0)default_fatal(sig,"raised by app native code");
        LinuxSiginfo si{};si.signo=static_cast<int32_t>(sig);si.code=t_pending_code[sig];si.u.kill.pid=t_pending_pid[sig];si.u.kill.uid=kAppUid;
        LinuxUcontext uc{};const uint64_t rsp=user_rsp_of(f);
        uc.flags=6;uc.stack=altstack_state(rsp);
        auto& m=uc.mc;m.r8=f->r8;m.r9=f->r9;m.r10=f->r10;m.r12=f->r12;m.r13=f->r13;m.r14=f->r14;m.r15=f->r15;m.rdi=f->rdi;m.rsi=f->rsi;
        m.rbp=f->rbp;m.rbx=f->rbx;m.rdx=f->rdx;m.rax=static_cast<uint64_t>(result);m.rcx=f->resume;m.r11=0x202;m.rsp=rsp;m.rip=f->resume;m.eflags=0x202;
        m.cs=0x33;m.ss=0x2b;
        alignas(64) uint8_t fx[512];asm volatile("fxsave %0":"=m"(fx));std::memset(fx+464,0,48);m.fpstate=reinterpret_cast<uint64_t>(fx);
        const bool altstack=(a.flags&kSA_ONSTACK) && !(t_altstack.flags&kSS_DISABLE) && !on_altstack(rsp);
        uc.sigmask=enter_handler(sig,a);m.oldmask=uc.sigmask;
        log_delivery(sig,si.code,(t_from_other&sigbit(sig))?"from another thread":altstack?"self, sigaltstack":"self");
        adr_bionic_call_handler(a.handler,sig,&si,&uc,altstack?t_altstack.sp+t_altstack.size:0);
        t_sigmask=uc.sigmask&~(sigbit(9)|sigbit(19));  // as rt_sigreturn: the mask of the ucontext
    }
}
// rt_sigreturn: the frame of a delivered fault (deliver_fault) is at the caller's stack: the
// handler returned to sa_restorer, which made this call; every register comes from the ucontext.
[[noreturn]] void sigreturn(SyscallFrame* f) {
    const auto* uc=reinterpret_cast<const LinuxUcontext*>(user_rsp_of(f));
    const LinuxSigcontext& m=uc->mc;
    CONTEXT c;std::memset(&c,0,sizeof c);RtlCaptureContext(&c);
    c.ContextFlags=CONTEXT_CONTROL|CONTEXT_INTEGER|CONTEXT_FLOATING_POINT;
    c.R8=m.r8;c.R9=m.r9;c.R10=m.r10;c.R11=m.r11;c.R12=m.r12;c.R13=m.r13;c.R14=m.r14;c.R15=m.r15;c.Rdi=m.rdi;c.Rsi=m.rsi;c.Rbp=m.rbp;c.Rbx=m.rbx;
    c.Rdx=m.rdx;c.Rax=m.rax;c.Rcx=m.rcx;c.Rsp=m.rsp;c.Rip=m.rip;
    constexpr uint32_t kFix=0x40000|0x800|0x400|0x80|0x40|0x10|0x4|0x1;  // AC OF DF SF ZF AF PF CF (not TF, not RF)
    c.EFlags=(c.EFlags&~kFix)|(static_cast<uint32_t>(m.eflags)&kFix);
    if(m.fpstate){std::memcpy(&c.FltSave,reinterpret_cast<const void*>(m.fpstate),512);c.MxCsr=c.FltSave.MxCsr&0xffff;c.FltSave.MxCsr=c.MxCsr;}
    t_sigmask=uc->sigmask&~(sigbit(9)|sigbit(19));
    if(m.fpstate && *reinterpret_cast<const uint32_t*>(m.fpstate+464)==kXstateMagic)
        asm volatile("xrstor64 (%0)"::"r"(m.fpstate),"a"(4),"d"(0):"memory");  // the upper halves only; what follows leaves them
    RtlRestoreContext(&c,nullptr);
    die("rt_sigreturn: the context could not be restored");
}
int64_t rw(int64_t fd,void* buffer,size_t count,bool write,const int64_t* offset) {
    Slot s=slot_of(fd);if(!valid(s))return -kEBADF;
    if(count>0x7ffff000)count=0x7ffff000;
    if(s.standard>=0) {
        if(offset)return -kESPIPE;
        if(!write)return s.standard==0?0:-kEBADF;
        if(s.standard==0)return -kEBADF;
        std::fwrite(buffer,1,count,stderr);std::fflush(stderr);return static_cast<int64_t>(count);
    }
    File& f=*s.file;
    if(f.directory)return -kEISDIR;
    if(f.kind!=Kind::file) {
        if(offset && f.kind!=Kind::device)return -kESPIPE;
        const int mode=f.status&kO_ACCMODE;
        if(f.kind==Kind::channel) {  // pipe ends
            if(write?mode==0:mode==kO_WRONLY)return -kEBADF;
            // A FIFO's openers all write into side 0's queue and read from it.
            if(write){const int64_t r=channel_write(f,*f.channel,f.channel->fifo?1:f.side,static_cast<const uint8_t*>(buffer),count,f.status&kO_NONBLOCK);
                if(r==-kEPIPE)broken_pipe(1,false);if(r==-kEAGAIN)++g_drained;return r;}
            for(;;) {
                const uint64_t seen=ready_generation();bool truncated=false;
                const int64_t r=channel_read_once(*f.channel,f.channel->fifo?0:f.side,static_cast<uint8_t*>(buffer),count,false,truncated);
                if(r>0)notify_ready();  // room for a writer that waits
                if(r!=-kEAGAIN)return r;
                if(f.status&kO_NONBLOCK){++g_drained;return r;}
                wait_change(seen,-1);
            }
        }
        if(f.kind==Kind::socket || f.kind==Kind::unix_socket) {
            IoVecL v{buffer,count};LinuxMsghdr m{};m.iov=&v;m.iovlen=1;
            return write?do_sendmsg(fd,&m,0,1):do_recvmsg(fd,&m,0);
        }
        if(f.kind==Kind::counter)return counter_rw(f,static_cast<uint8_t*>(buffer),count,write);
        if(f.kind==Kind::timer)return write?-kEINVAL:timer_read(f,static_cast<uint8_t*>(buffer),count);
        if(f.kind==Kind::notify)return write?-kEBADF:notify_read(f,static_cast<uint8_t*>(buffer),count);
        if(f.kind==Kind::device)return device_rw(f,buffer,count,write,offset);
        return -kEINVAL;  // epoll
    }
    const int access=f.status&kO_ACCMODE;
    if(write && access==0)return -kEBADF;
    if(!write && access==kO_WRONLY)return -kEBADF;
    std::lock_guard<std::mutex> guard(f.position);
    LARGE_INTEGER saved{};
    if(offset) {
        if(f.pipe)return -kESPIPE;
        if(*offset<0)return -kEINVAL;
        LARGE_INTEGER zero{};SetFilePointerEx(f.handle,zero,&saved,FILE_CURRENT);
        LARGE_INTEGER to;to.QuadPart=*offset;if(!SetFilePointerEx(f.handle,to,nullptr,FILE_BEGIN))return -kEINVAL;
    } else if(write && (f.status&kO_APPEND) && !f.pipe){LARGE_INTEGER zero{};SetFilePointerEx(f.handle,zero,nullptr,FILE_END);}
    if(write && f.memory>=0) {
        LARGE_INTEGER zero{},at{};
        const bool sealed=(seals_of(f)&(kSealWrite|kSealFutureWrite)) || !SetFilePointerEx(f.handle,zero,&at,FILE_CURRENT) ||
            !may_write_to(f,static_cast<uint64_t>(at.QuadPart)+count);
        if(sealed){if(offset)SetFilePointerEx(f.handle,saved,nullptr,FILE_BEGIN);return -kEPERM;}
    }
    DWORD done=0;
    const BOOL ok=write?WriteFile(f.handle,buffer,static_cast<DWORD>(count),&done,nullptr):ReadFile(f.handle,buffer,static_cast<DWORD>(count),&done,nullptr);
    const DWORD error=ok?0:GetLastError();
    if(offset)SetFilePointerEx(f.handle,saved,nullptr,FILE_BEGIN);
    if(!ok){if(!write && error==ERROR_BROKEN_PIPE)return 0;return -linux_error(error);}
    return static_cast<int64_t>(done);
}
struct IoVec {void* base;size_t length;};
int64_t vector_rw(int64_t fd,const IoVec* iov,int64_t count,bool write,const int64_t* offset) {
    if(count<0 || count>1024)return -kEINVAL;
    {Slot s=slot_of(fd);
     if(s.file && (s.file->kind==Kind::socket || s.file->kind==Kind::unix_socket)) {
        if(offset)return -kESPIPE;
        LinuxMsghdr m{};m.iov=reinterpret_cast<IoVecL*>(const_cast<IoVec*>(iov));m.iovlen=static_cast<uint64_t>(count);
        return write?do_sendmsg(fd,&m,0,20):do_recvmsg(fd,&m,0);
     }}
    int64_t total=0;int64_t at=offset?*offset:0;
    for(int64_t i=0;i<count;++i) {
        if(!iov[i].length)continue;
        const int64_t r=rw(fd,iov[i].base,iov[i].length,write,offset?&at:nullptr);
        if(r<0)return total?total:r;
        total+=r;at+=r;
        if(static_cast<size_t>(r)<iov[i].length)break;
    }
    return total;
}
// /proc/self's symbolic links (also /proc/<this pid>/): fd/N names the open
// file in the guest file system (realpath in bionic reads it), as Linux names
// pipes, sockets and anonymous inodes; cwd and root are "/", exe the app
// process's executable. 1 with the target, 0 for another name, or -errno.
int64_t proc_link(const std::string& name,std::string& target) {
    const std::string guest=!name.empty() && name[0]=='/'?name:"/"+name;
    std::string rest;
    const std::string self="/proc/self/",pid="/proc/"+std::to_string(GetCurrentProcessId())+"/";
    if(guest.compare(0,self.size(),self)==0)rest=guest.substr(self.size());
    else if(guest.compare(0,pid.size(),pid)==0)rest=guest.substr(pid.size());
    else return 0;
    if(rest=="cwd" || rest=="root"){target="/";return 1;}
    if(rest=="exe"){target="/system/bin/app_process64";return 1;}
    if(rest.compare(0,3,"fd/")!=0 || rest.size()==3 || rest.size()>13)return -kENOENT;
    int64_t fd=0;
    for(size_t i=3;i<rest.size();++i){if(rest[i]<'0' || rest[i]>'9')return -kENOENT;fd=fd*10+(rest[i]-'0');}
    Slot s=slot_of(fd);if(!valid(s))return -kENOENT;
    if(s.standard>=0){target="/dev/null";return 1;}  // an app process's standard streams
    File& f=*s.file;
    const auto inode=std::to_string(reinterpret_cast<uintptr_t>(s.file.get())>>4);
    switch(f.kind) {
    case Kind::channel:target="pipe:["+inode+"]";return 1;
    case Kind::socket:case Kind::unix_socket:target="socket:["+inode+"]";return 1;
    case Kind::counter:target="anon_inode:[eventfd]";return 1;
    case Kind::epoll:target="anon_inode:[eventpoll]";return 1;
    case Kind::timer:target="anon_inode:[timerfd]";return 1;
    case Kind::notify:target="anon_inode:inotify";return 1;
    case Kind::device:target=f.guest;return 1;
    case Kind::file:break;
    }
    // Only a guest name: a file outside the guest file system has none to give.
    std::wstring host;
    if(!adr_system_mount::restore_handle(f.handle,host))return -kENOENT;
    const int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,host.data(),static_cast<int>(host.size()),nullptr,0,nullptr,nullptr);
    if(bytes<=0)return -kENOENT;
    target.assign(static_cast<size_t>(bytes),'\0');
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,host.data(),static_cast<int>(host.size()),target.data(),bytes,nullptr,nullptr);
    return 1;
}
// ------------------------------------------------------------------ FIFOs
// mkfifo (mknodat with S_IFIFO). Windows has no FIFO file type, and a named pipe is no file of a
// directory, so a FIFO is a regular file of the guest directory holding a 16-byte marker: it is
// created where Linux creates the FIFO, exists for stat (S_IFIFO) and unlink as one, and every
// open of it in this process joins one in-process channel with a pipe's semantics (64 KiB, reads
// wait for data and end at no writer, writes fail with EPIPE at no reader, open of one end waits
// for the other unless O_NONBLOCK, O_RDWR never waits, O_WRONLY|O_NONBLOCK without a reader is
// ENXIO). Its data is never written to the file. An app runs as one process here, so every user
// of the FIFO (Realm's commit notifications, Element: matrix run 49369399500) is in it.
constexpr char kFifoMarker[16]={'\x7f','A','N','D','R','O','D','O','S','-','F','I','F','O','\n','\0'};
constexpr char kSocketMarker[16]={'\x7f','A','N','D','R','O','D','O','S','-','S','O','C','K','\n','\0'};  // an AF_UNIX path (unix_path_key)
static_assert(sizeof kFifoMarker==sizeof kSocketMarker);
bool fifo_marker(HANDLE h,const BY_HANDLE_FILE_INFORMATION& info,const char* marker=kFifoMarker) {
    if((info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) || info.nFileSizeHigh || info.nFileSizeLow!=sizeof kFifoMarker)return false;
    char bytes[sizeof kFifoMarker]{};DWORD got=0;OVERLAPPED at{};
    if(!ReadFile(h,bytes,sizeof bytes,&got,&at) || got!=sizeof bytes)return false;
    LARGE_INTEGER zero{};SetFilePointerEx(h,zero,nullptr,FILE_BEGIN);
    return std::memcmp(bytes,marker,sizeof bytes)==0;
}
// True when the host file is a FIFO's marker (opened for reading to look).
bool fifo_path(const std::wstring& host,BY_HANDLE_FILE_INFORMATION* info_out=nullptr,const char* marker=kFifoMarker) {
    HANDLE h=open_host(host,GENERIC_READ,OPEN_EXISTING);if(h==INVALID_HANDLE_VALUE)return false;
    BY_HANDLE_FILE_INFORMATION info{};const bool fifo=GetFileInformationByHandle(h,&info) && fifo_marker(h,info,marker);
    CloseHandle(h);if(fifo && info_out)*info_out=info;
    return fifo;
}
int64_t unix_path_key(const std::string& path,bool create,std::string& key) {
    std::wstring host;if(int64_t r=resolve(kATFdcwd,path.c_str(),host))return r;
    BY_HANDLE_FILE_INFORMATION info{};
    if(create) {
        HANDLE h=CreateFileW(host.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE){const DWORD e=GetLastError();return e==ERROR_FILE_EXISTS || e==ERROR_ALREADY_EXISTS?-kEADDRINUSE:-linux_error(e);}
        DWORD done=0;const bool written=WriteFile(h,kSocketMarker,sizeof kSocketMarker,&done,nullptr) && done==sizeof kSocketMarker && GetFileInformationByHandle(h,&info);
        CloseHandle(h);if(!written){DeleteFileW(host.c_str());return -kEIO;}
    } else if(!fifo_path(host,&info,kSocketMarker)) {
        const DWORD attributes=GetFileAttributesW(host.c_str());
        return attributes==INVALID_FILE_ATTRIBUTES?-linux_error(GetLastError()):-kECONNREFUSED;  // a file that is no socket
    }
    key="file:"+std::to_string(info.dwVolumeSerialNumber)+":"+std::to_string((static_cast<uint64_t>(info.nFileIndexHigh)<<32)|info.nFileIndexLow);
    return 0;
}
std::mutex g_fifo_lock;std::map<std::string,std::weak_ptr<Channel>>& g_fifos=*new std::map<std::string,std::weak_ptr<Channel>>;
int64_t fifo_open(const BY_HANDLE_FILE_INFORMATION& info,int64_t flags,const std::string& guest) {
    const int access=static_cast<int>(flags&kO_ACCMODE);if(access==3)return -kEINVAL;
    const std::string key=std::to_string(info.dwVolumeSerialNumber)+":"+std::to_string((static_cast<uint64_t>(info.nFileIndexHigh)<<32)|info.nFileIndexLow);
    std::shared_ptr<Channel> c;
    {std::lock_guard<std::mutex> guard(g_fifo_lock);auto& known=g_fifos[key];c=known.lock();
     if(!c){c=std::make_shared<Channel>();c->fifo=true;known=c;}}
    {std::lock_guard<std::mutex> guard(c->lock);if(access!=1)++c->readers;if(access!=0)++c->writers;++c->arrivals[0];++c->arrivals[1];}
    notify_ready();
    // From here the file's destructor (fifo_close) gives the counts back on every early return.
    auto file=std::make_shared<File>();file->kind=Kind::channel;file->channel=c;file->side=access==1?1:0;file->pipe=true;
    file->status=static_cast<int>(flags&(kO_ACCMODE|kO_NONBLOCK));file->guest=guest;
    const bool nonblocking=flags&kO_NONBLOCK;
    if(access==1 && nonblocking){std::lock_guard<std::mutex> guard(c->lock);if(c->readers==0)return -kENXIO;}
    if(access!=2 && !nonblocking) {
        for(;;) {
            const uint64_t seen=ready_generation();
            {std::lock_guard<std::mutex> guard(c->lock);if(access==0?c->writers>0:c->readers>0)break;}
            wait_change(seen,-1);
        }
    }
    return install(std::move(file),flags&kO_CLOEXEC);
}
int64_t do_mknodat(int64_t dirfd,const char* path,int64_t mode) {
    const uint32_t type=static_cast<uint32_t>(mode)&0170000;
    // Device nodes need CAP_MKNOD (an app has none); sockets are made by bind.
    if(type!=0010000 && type!=0100000 && type!=0)return unsupported_option(259,"file type (an app may make FIFOs and regular files)",type,-kEPERM);
    std::wstring host;if(int64_t r=resolve(dirfd,path,host))return r;
    HANDLE h=CreateFileW(host.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE){const DWORD e=GetLastError();return e==ERROR_FILE_EXISTS || e==ERROR_ALREADY_EXISTS?-kEEXIST:-linux_error(e);}
    bool written=true;
    if(type==0010000){DWORD done=0;written=WriteFile(h,kFifoMarker,sizeof kFifoMarker,&done,nullptr) && done==sizeof kFifoMarker;}
    CloseHandle(h);
    if(!written){DeleteFileW(host.c_str());return -kEIO;}
    if(type!=0010000 && !(mode&0222))SetFileAttributesW(host.c_str(),FILE_ATTRIBUTE_READONLY);  // as openat's O_CREAT
    return 0;
}
int64_t do_openat(int64_t dirfd,const char* path,int64_t flags,int64_t mode) {
    if(const int device=device_of(path)) {
        if(device==kPropertyDevice) {  // root's, 0444
            if((flags&kO_ACCMODE)!=0 || (flags&(kO_CREAT|kO_TRUNC)))return -kEACCES;
            if(flags&kO_DIRECTORY)return -kENOTDIR;
            if(!property_area().section)return -kENOMEM;
        }
        if(device==kProcDevice) {
            if((flags&kO_ACCMODE)!=0 || (flags&kO_TRUNC))return -kEACCES;
            if(flags&kO_DIRECTORY)return -kENOTDIR;
        }
        auto file=std::make_shared<File>();if(device==kProcDevice)adr_proc::text(path,&file->text);
        file->kind=Kind::device;file->device=device;file->status=static_cast<int>(flags&(kO_ACCMODE|kO_APPEND|kO_NONBLOCK));
        file->guest=path;return install(std::move(file),flags&kO_CLOEXEC);
    }
    std::wstring host;std::string guest;if(int64_t r=resolve(dirfd,path,host,&guest))return r;
    const int access=flags&kO_ACCMODE;
    DWORD desired=access==kO_WRONLY?GENERIC_WRITE:access==kO_RDWR?GENERIC_READ|GENERIC_WRITE:GENERIC_READ;
    if(flags&kO_PATH)desired=FILE_READ_ATTRIBUTES;
    DWORD disposition=OPEN_EXISTING;
    if(flags&kO_CREAT)disposition=(flags&kO_EXCL)?CREATE_NEW:(flags&kO_TRUNC)?CREATE_ALWAYS:OPEN_ALWAYS;
    else if(flags&kO_TRUNC)disposition=TRUNCATE_EXISTING;
    if((flags&kO_TRUNC) && access==0)desired|=GENERIC_WRITE;
    // A FIFO ignores O_TRUNC: look before a truncating open could empty its marker.
    {BY_HANDLE_FILE_INFORMATION fifo{};if((flags&kO_TRUNC) && !(flags&kO_PATH) && fifo_path(host,&fifo))return fifo_open(fifo,flags,guest);
     if((flags&kO_TRUNC) && !(flags&kO_PATH) && fifo_path(host,nullptr,kSocketMarker))return -kENXIO;}  // a socket's file is not opened
    HANDLE h=open_host(host,desired,disposition);
    if(h==INVALID_HANDLE_VALUE && GetLastError()==ERROR_ACCESS_DENIED && access==0 && !(flags&(kO_CREAT|kO_TRUNC))) {
        // A directory opened for reading (opendir) needs only listing rights.
        h=open_host(host,FILE_LIST_DIRECTORY|FILE_READ_ATTRIBUTES,OPEN_EXISTING);
    }
    if(h==INVALID_HANDLE_VALUE)return -linux_error(GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};GetFileInformationByHandle(h,&info);
    const bool dir=info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY;
    if((flags&kO_DIRECTORY) && !dir){CloseHandle(h);return -kENOTDIR;}
    if(dir && access!=0){CloseHandle(h);return -kEISDIR;}
    if(!dir && !(flags&kO_PATH) && info.nFileSizeLow==sizeof kFifoMarker && !info.nFileSizeHigh &&
       (access==kO_WRONLY?fifo_path(host):fifo_marker(h,info))){CloseHandle(h);return fifo_open(info,flags,guest);}
    if(!dir && !(flags&kO_PATH) && info.nFileSizeLow==sizeof kSocketMarker && !info.nFileSizeHigh && fifo_path(host,nullptr,kSocketMarker)){CloseHandle(h);return -kENXIO;}
    if((flags&kO_CREAT) && !(mode&0222))SetFileAttributesW(host.c_str(),FILE_ATTRIBUTE_READONLY);
    auto file=std::make_shared<File>();file->handle=h;file->directory=dir;file->status=static_cast<int>(flags&(kO_ACCMODE|kO_APPEND|kO_NONBLOCK));
    file->guest=guest;while(file->guest.size()>1 && file->guest.back()=='/')file->guest.pop_back();
    return install(std::move(file),flags&kO_CLOEXEC);
}
// statfs and fstatfs: the file system that holds the file, from its
// handle (NtQueryVolumeInformationFile, FileFsFullSizeInformation, needs no
// volume-wide rights, as libcore's statvfs takes it). The guest's file
// systems report as ext4 (f_type 0xEF53, as /data on many devices); Windows
// keeps no inode counts (f_files and f_ffree 0); a read-only volume is
// ST_RDONLY. Material Files asks for both (matrix run 49278704350).
struct LinuxStatfs {int64_t type,bsize;uint64_t blocks,bfree,bavail,files,ffree;int32_t fsid[2];int64_t namelen,frsize,flags,spare[4];};
static_assert(sizeof(LinuxStatfs)==120,"struct statfs (x86_64)");
struct FsFullSizeInformation {LARGE_INTEGER total,caller_available,actual_available;ULONG sectors_per_unit,bytes_per_sector;};
struct IoStatus {union {LONG status;void* pointer;};ULONG_PTR information;};
int64_t statfs_handle(HANDLE handle,LinuxStatfs* out) {
    if(!out)return -kEFAULT;
    using Query=LONG (WINAPI*)(HANDLE,IoStatus*,void*,ULONG,ULONG);
    static const auto query=reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQueryVolumeInformationFile"));
    FsFullSizeInformation size{};IoStatus status{};
    constexpr ULONG kFileFsFullSizeInformation=7;
    if(!query || query(handle,&status,&size,sizeof(size),kFileFsFullSizeInformation)<0 || !size.sectors_per_unit || !size.bytes_per_sector)return -kEIO;
    DWORD serial=0,component=0,flags=0;
    if(!GetVolumeInformationByHandleW(handle,nullptr,0,&serial,&component,&flags,nullptr,0))return -linux_error(GetLastError());
    const int64_t unit=static_cast<int64_t>(size.sectors_per_unit)*size.bytes_per_sector;
    std::memset(out,0,sizeof(*out));
    out->type=0xEF53;out->bsize=unit;out->frsize=unit;
    out->blocks=static_cast<uint64_t>(size.total.QuadPart);out->bfree=static_cast<uint64_t>(size.actual_available.QuadPart);
    out->bavail=static_cast<uint64_t>(size.caller_available.QuadPart);
    out->fsid[0]=static_cast<int32_t>(serial);out->namelen=component?component:255;
    out->flags=(flags&FILE_READ_ONLY_VOLUME)?1:0;  // ST_RDONLY
    return 0;
}
int64_t do_stat_path(int64_t dirfd,const char* path,LinuxStat* out,int64_t flags) {
    if(!out)return -kEFAULT;
    if(path && !*path && (flags&0x1000)) {  // AT_EMPTY_PATH
        Slot s=slot_of(dirfd);if(!valid(s))return -kEBADF;
        if(s.standard>=0){fill_standard_stat(out);return 0;}
        if(s.file->kind!=Kind::file) {
            // Sockets, pipes, devices and anonymous inodes (eventfd, epoll), as Linux reports them.
            std::memset(out,0,sizeof *out);out->uid=kAppUid;out->gid=kAppUid;out->nlink=1;out->blksize=4096;
            out->ino=reinterpret_cast<uintptr_t>(s.file.get())>>4;const LinuxTimespec now=realtime();out->atime=out->mtime=out->ctime=now;
            if(s.file->kind==Kind::device && s.file->device==kPropertyDevice){fill_property_area_stat(out);return 0;}
            if(s.file->kind==Kind::device && s.file->device==kProcDevice){fill_proc_stat(out);return 0;}
            switch(s.file->kind) {
            case Kind::channel:out->mode=010000|0600;out->dev=0xd;break;                               // S_IFIFO (pipefs)
            case Kind::socket:case Kind::unix_socket:out->mode=0140000|0777;out->dev=0x8;break;          // S_IFSOCK (sockfs)
            case Kind::device:out->mode=020000|0666;out->rdev=s.file->device==1?0x103:s.file->device==2?0x105:0x109;out->dev=0x6;break;  // 1:3, 1:5, 1:9
            default:out->mode=0600;out->dev=0xe;break;                                                  // anon_inode
            }
            return 0;
        }
        BY_HANDLE_FILE_INFORMATION info;if(!GetFileInformationByHandle(s.file->handle,&info))return -linux_error(GetLastError());
        fill_stat(info,out);return 0;
    }
    if(const int device=device_of(path);device==kPropertyDevice){fill_property_area_stat(out);return 0;}
    else if(device==kProcDevice){fill_proc_stat(out);return 0;}
    std::wstring host;if(int64_t r=resolve(dirfd,path,host))return r;
    HANDLE h=open_host(host,FILE_READ_ATTRIBUTES,OPEN_EXISTING);
    if(h==INVALID_HANDLE_VALUE)return -linux_error(GetLastError());
    BY_HANDLE_FILE_INFORMATION info;const BOOL ok=GetFileInformationByHandle(h,&info);const DWORD e=GetLastError();CloseHandle(h);
    if(!ok)return -linux_error(e);
    fill_stat(info,out);
    // A FIFO's marker file (mknodat): a FIFO, of no size, as Linux reports it.
    if(!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) && !info.nFileSizeHigh && info.nFileSizeLow==sizeof kFifoMarker && fifo_path(host))
        {out->mode=010000|0600;out->size=0;out->blocks=0;}
    else if(!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) && !info.nFileSizeHigh && info.nFileSizeLow==sizeof kSocketMarker && fifo_path(host,nullptr,kSocketMarker))
        {out->mode=0140000|0700;out->size=0;out->blocks=0;}  // a bound AF_UNIX path
    return 0;
}
int64_t do_getdents(int64_t fd,uint8_t* buffer,size_t size) {
    Slot s=slot_of(fd);if(!valid(s))return -kEBADF;
    if(!s.file || !s.file->directory)return -kENOTDIR;
    File& f=*s.file;std::lock_guard<std::mutex> guard(f.position);
    if(!f.listed) {
        std::wstring host;if(int64_t r=host_name(f.guest,host))return r;
        WIN32_FIND_DATAW data;HANDLE find=FindFirstFileW((host+L"\\*").c_str(),&data);
        if(find!=INVALID_HANDLE_VALUE) {
            do {
                adr_system_path::guest_characters_in(data.cFileName);  // stand-ins of ':', '?', '|' and others
                char name[1024];const int n=WideCharToMultiByte(CP_UTF8,0,data.cFileName,-1,name,sizeof name,nullptr,nullptr);
                if(n>0)f.listing.emplace_back(name,(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)?4:8);  // DT_DIR, DT_REG
            } while(FindNextFileW(find,&data));
            FindClose(find);
        }
        bool dot=false,dotdot=false;for(const auto& e:f.listing){dot|=e.first==".";dotdot|=e.first=="..";}
        if(!dotdot)f.listing.insert(f.listing.begin(),{"..",4});
        if(!dot)f.listing.insert(f.listing.begin(),{".",4});
        f.listed=true;
    }
    size_t used=0;
    while(f.next<f.listing.size()) {
        const auto& e=f.listing[f.next];const size_t length=(19+e.first.size()+1+7)&~size_t(7);
        if(used+length>size){if(!used)return -kEINVAL;break;}
        uint8_t* d=buffer+used;std::memset(d,0,length);
        const uint64_t ino=f.next+1;const int64_t off=static_cast<int64_t>(f.next+1);const uint16_t reclen=static_cast<uint16_t>(length);
        std::memcpy(d,&ino,8);std::memcpy(d+8,&off,8);std::memcpy(d+16,&reclen,2);d[18]=e.second;std::memcpy(d+19,e.first.c_str(),e.first.size()+1);
        used+=length;++f.next;
    }
    return static_cast<int64_t>(used);
}
// A memory file: a temporary file that goes with its last handle, as Java's SharedMemory
// (owned_files.cpp), or the file of `handle`, which it takes.
int64_t memory_file(HANDLE handle,uint64_t size,int allowed,bool cloexec,int seals=kSealShrink|kSealGrow) {
    if(handle==INVALID_HANDLE_VALUE) {
        wchar_t directory[MAX_PATH+1]{},path[MAX_PATH+1]{};const DWORD length=GetTempPathW(MAX_PATH+1,directory);
        if(!length || length>MAX_PATH || !GetTempFileNameW(directory,L"mfd",0,path))return -linux_error(GetLastError());
        handle=CreateFileW(path,GENERIC_READ|GENERIC_WRITE|GENERIC_EXECUTE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,CREATE_ALWAYS,
            FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
        if(handle==INVALID_HANDLE_VALUE){const DWORD error=GetLastError();DeleteFileW(path);return -linux_error(error);}
        FILE_END_OF_FILE_INFO end{};end.EndOfFile.QuadPart=static_cast<int64_t>(size);
        if(size && !SetFileInformationByHandle(handle,FileEndOfFileInfo,&end,sizeof end)){const DWORD error=GetLastError();CloseHandle(handle);return -linux_error(error);}
    }
    auto f=std::make_shared<File>();f->handle=handle;f->status=kO_RDWR;f->guest="/memfd:";f->memory=allowed;f->seals=seals;
    return install(std::move(f),cloexec);
}
// MAP_FIXED over pages of one mapping or of one loaded library: they become fresh zero pages, or a
// copy of the file's (private, or never written through this mapping). A packed library (UPX)
// puts its own code and data back this way, in its own place. -ENODEV: no such range.
int64_t do_mprotect(uintptr_t address,size_t length,int prot);
int64_t replace_pages(uintptr_t address,size_t size,int prot,HANDLE file,uint64_t offset) {
    std::lock_guard<std::recursive_mutex> own(g_own_lock);
    auto library=g_libraries.upper_bound(address);
    const bool in_library=library!=g_libraries.begin() && address+size<=(--library)->second;
    {
        std::lock_guard<std::mutex> guard(g_memory_lock);
        const auto it=region_of(address);
        if(!in_library && (it==g_regions.end() || it->second.view || address+size>it->first+it->second.size))return -kENODEV;
    }
    for(const CodeImage& image:g_images) {  // the loader's changes of this code go with it
        const uintptr_t from=std::max(address,image.start),to=std::min(address+size,image.end);
        if(from<to)if(const int64_t r=protect_own_code(image,from,to,kPROT_READ|kPROT_WRITE))return r;
    }
    {
        std::lock_guard<std::mutex> guard(g_memory_lock);
        if(!fresh_pages(address,size,kPROT_READ|kPROT_WRITE))return -kENOMEM;
    }
    for(uint64_t done=0;file && done<size;) {  // past the file's end: zeros
        OVERLAPPED at{};at.Offset=static_cast<DWORD>(offset+done);at.OffsetHigh=static_cast<DWORD>((offset+done)>>32);
        DWORD got=0;
        if(!ReadFile(file,reinterpret_cast<void*>(address+done),static_cast<DWORD>(std::min<uint64_t>(size-done,1u<<30)),&got,&at)) {
            if(const DWORD e=GetLastError();e!=ERROR_HANDLE_EOF)return -linux_error(e);
            break;
        }
        if(!got)break;
        done+=got;
    }
    return prot==(kPROT_READ|kPROT_WRITE)?0:do_mprotect(address,size,prot);
}
int64_t do_mmap(uintptr_t address,size_t length,int prot,int flags,int64_t fd,int64_t offset) {
    if(!length || (offset&(kPage-1)))return -kEINVAL;
    const size_t size=round_up(length,kPage);
    if(flags&kMAP_ANONYMOUS) {
        if((flags&(kMAP_FIXED|kMAP_FIXED_NOREPLACE))==kMAP_FIXED && !(address&(kPage-1)))
            if(const int64_t r=replace_pages(address,size,prot,nullptr,0);r!=-kENODEV)return r?r:static_cast<int64_t>(address);
        std::lock_guard<std::mutex> guard(g_memory_lock);
        if(flags&(kMAP_FIXED|kMAP_FIXED_NOREPLACE)) {
            if(address&(kPage-1))return -kEINVAL;
            auto it=region_of(address);
            if(it!=g_regions.end() && (flags&kMAP_FIXED_NOREPLACE))return -kEEXIST;
            if(it!=g_regions.end() || ((flags&kMAP_FIXED) && region_of(address+size-1)!=g_regions.end()))
                return unsupported_option(9,"MAP_FIXED across mappings at",static_cast<int64_t>(address),-kEINVAL);
            void* p=VirtualAlloc(reinterpret_cast<void*>(address),size,MEM_RESERVE|(prot?MEM_COMMIT:0),protection(prot));
            if(!p || reinterpret_cast<uintptr_t>(p)!=address){if(p)VirtualFree(p,0,MEM_RELEASE);return -kENOMEM;}
            g_regions[address]={size,false,nullptr};return static_cast<int64_t>(address);
        }
        void* p=reserve_for_app(size,prot?MEM_COMMIT:0,protection(prot));
        if(!p)return -kENOMEM;
        g_regions[reinterpret_cast<uintptr_t>(p)]={size,false,nullptr};return reinterpret_cast<int64_t>(p);
    }
    Slot s=slot_of(fd);if(!s.file || s.file->directory)return -kEBADF;
    const bool write=prot&kPROT_WRITE,shared=flags&kMAP_SHARED;
    if(write && shared && (s.file->status&kO_ACCMODE)==0)return -kEACCES;
    if(shared && s.file->memory>=0 && (prot&7&~s.file->memory))return -kEPERM;
    if(flags&(kMAP_FIXED|kMAP_FIXED_NOREPLACE)) {
        // A copy of the file's pages: what is written to the file later does not show.
        if((flags&kMAP_FIXED) && !(flags&kMAP_FIXED_NOREPLACE) && !(address&(kPage-1)) && s.file->kind==Kind::file && !(write && shared))
            if(const int64_t r=replace_pages(address,size,prot,s.file->handle,static_cast<uint64_t>(offset));r!=-kENODEV)return r?r:static_cast<int64_t>(address);
        return unsupported_option(9,"MAP_FIXED file mapping at",static_cast<int64_t>(address),-kEINVAL);
    }
    if(s.file->kind==Kind::device && s.file->device==kPropertyDevice) {
        // The property area (above): a view of its section, from its start.
        const auto& area=property_area();
        if(offset!=0 || length>area.size)return unsupported_option(9,"property area mapping of length",static_cast<int64_t>(length),-kEINVAL);
        if(prot&kPROT_EXEC)return -kEACCES;
        HANDLE section=nullptr;
        if(!DuplicateHandle(GetCurrentProcess(),area.section,GetCurrentProcess(),&section,0,FALSE,DUPLICATE_SAME_ACCESS))return -linux_error(GetLastError());
        const DWORD how=write?FILE_MAP_COPY:FILE_MAP_READ;
        void* view=nullptr;
        for(int attempt=0;!view && attempt<16;++attempt) {
            void* place=adr_arm32::active()?adr_arm32::low_place(length):nullptr;
            view=MapViewOfFileEx(section,how,0,0,length,place);if(!place)break;
        }
        if(!view){const DWORD e=GetLastError();CloseHandle(section);return -linux_error(e);}
        std::lock_guard<std::mutex> guard(g_memory_lock);g_regions[reinterpret_cast<uintptr_t>(view)]={size,true,section,reinterpret_cast<uintptr_t>(view)};
        return reinterpret_cast<int64_t>(view);
    }
    DWORD access=write?(shared?FILE_MAP_WRITE:FILE_MAP_COPY):FILE_MAP_READ;
    if(prot&kPROT_EXEC)access|=FILE_MAP_EXECUTE;
    // Views start at the allocation granularity (64 KiB); Linux only needs page-aligned offsets
    // (SQLite maps its -shm file in 32 KiB regions): the view starts below and the address
    // returned is inside it.
    const uint64_t aligned=static_cast<uint64_t>(offset)&~0xffffULL,delta=static_cast<uint64_t>(offset)-aligned;
    LARGE_INTEGER file_size{};if(!GetFileSizeEx(s.file->handle,&file_size))return -linux_error(GetLastError());
    // Linux maps past the end of the file: the pages wholly beyond it raise SIGBUS when touched.
    // The view covers the file's part; the rest of the range stays inaccessible (reserved where
    // Windows lets it be), and a fault there is SIGBUS (BUS_ADRERR, deliver_fault).
    const uint64_t want=delta+length,in_file=static_cast<uint64_t>(file_size.QuadPart)>aligned?static_cast<uint64_t>(file_size.QuadPart)-aligned:0;
    const uint64_t view_size=std::min(want,in_file);
    HANDLE section=nullptr;
    if(view_size) {
        section=CreateFileMappingW(s.file->handle,nullptr,write&&shared?PAGE_READWRITE:(prot&kPROT_EXEC?PAGE_EXECUTE_READ:PAGE_READONLY),0,0,nullptr);
        if(!section)return -linux_error(GetLastError());
    }
    for(int attempt=0;attempt<16;++attempt) {
        void* base=reserve_for_app(round_up(want,0x10000),0,PAGE_NOACCESS);
        if(!base){if(section)CloseHandle(section);return -kENOMEM;}
        const uintptr_t b=reinterpret_cast<uintptr_t>(base);
        if(view_size==want) {  // all of it inside the file: a plain view
            VirtualFree(base,0,MEM_RELEASE);
            void* view=MapViewOfFileEx(section,access,static_cast<DWORD>(aligned>>32),static_cast<DWORD>(aligned),want,adr_arm32::active()?base:nullptr);
            if(!view && adr_arm32::active() && attempt<15 && GetLastError()==ERROR_INVALID_ADDRESS)continue;  // another thread took the range
            if(!view){const DWORD e=GetLastError();CloseHandle(section);return -linux_error(e);}
            const uintptr_t p=reinterpret_cast<uintptr_t>(view)+delta;
            std::lock_guard<std::mutex> guard(g_memory_lock);g_regions[p]={size,true,section,reinterpret_cast<uintptr_t>(view)};
            return static_cast<int64_t>(p);
        }
        if(!view_size) {  // nothing of the file: the whole range is beyond its end
            const uintptr_t p=b+delta;
            std::lock_guard<std::mutex> guard(g_memory_lock);g_regions[p]={size,true,nullptr,0,p,b};
            return static_cast<int64_t>(p);
        }
        VirtualFree(base,0,MEM_RELEASE);
        void* view=MapViewOfFileEx(section,access,static_cast<DWORD>(aligned>>32),static_cast<DWORD>(aligned),view_size,base);
        if(!view)continue;  // another thread took the range: again
        const uintptr_t eof_page=b+round_up(view_size,kPage),tail=b+round_up(view_size,0x10000),end=b+round_up(want,kPage);
        uintptr_t reserved=0;
        if(end>tail) {
            if(!VirtualAlloc(reinterpret_cast<void*>(tail),end-tail,MEM_RESERVE,PAGE_NOACCESS)){UnmapViewOfFile(view);continue;}
            reserved=tail;
        }
        const uintptr_t p=b+delta;
        std::lock_guard<std::mutex> guard(g_memory_lock);g_regions[p]={size,true,section,b,eof_page,reserved};
        return static_cast<int64_t>(p);
    }
    if(section)CloseHandle(section);
    return -kENOMEM;
}
int64_t do_munmap(uintptr_t address,size_t length,uint64_t user_rsp) {
    if((address&(kPage-1)) || !length)return -kEINVAL;
    const uintptr_t end=address+round_up(length,kPage);
    // A thread unmapping the stack it runs on (pthread_exit of a detached thread): done after
    // it has left the stack (finish_child).
    if(t_record && user_rsp>=address && user_rsp<end){t_record->deferred_unmap=address;t_record->deferred_size=end-address;return 0;}
    std::lock_guard<std::mutex> guard(g_memory_lock);
    auto it=g_regions.lower_bound(address);
    if(it!=g_regions.begin()){auto prev=std::prev(it);if(prev->first+prev->second.size>address)it=prev;}
    for(;;) {
        if(it==g_regions.end() || it->first>=end)break;
        const uintptr_t base=it->first;const Region region=it->second;
        const uintptr_t from=std::max(address,base),to=std::min<uintptr_t>(end,base+region.size);
        if(region.view) {
            if(from!=base || to!=base+region.size)return unsupported_option(11,"partial unmap of a file mapping at",static_cast<int64_t>(address),-kEINVAL);
            if(region.section){UnmapViewOfFile(reinterpret_cast<void*>(region.view_base?region.view_base:base));CloseHandle(region.section);}
            if(region.tail_reserve)VirtualFree(reinterpret_cast<void*>(region.tail_reserve),0,MEM_RELEASE);it=g_regions.erase(it);continue;
        }
        if(from==base && to==base+region.size){VirtualFree(reinterpret_cast<void*>(base),0,MEM_RELEASE);it=g_regions.erase(it);continue;}
        each_run(from,to,[](uintptr_t at,size_t n,const MEMORY_BASIC_INFORMATION& mbi){
            if(mbi.State==MEM_COMMIT)VirtualFree(reinterpret_cast<void*>(at),n,MEM_DECOMMIT);return true;});
        it=g_regions.upper_bound(base);
    }
    return 0;  // Linux: unmapping pages that are not mapped succeeds
}
// mremap of an anonymous mapping (bionic's __cxa_atexit grows its handler table so; Flutter's
// libraries register many, Aves): a mapping shrinks in place (its tail unmapped); it grows with
// MREMAP_MAYMOVE into a new mapping that receives its pages (committed runs copied, each run's
// protection kept, the new tail with the last run's), and the old mapping is unmapped. Growing
// without MREMAP_MAYMOVE answers ENOMEM, as Linux does when the following pages are taken; file
// mappings, MREMAP_FIXED and MREMAP_DONTUNMAP are refused (EINVAL, logged).
int64_t do_mremap(uintptr_t address,size_t old_length,size_t new_length,int64_t flags,uint64_t user_rsp) {
    if(address&(kPage-1))return -kEINVAL;
    if(flags&~1LL)return unsupported_option(25,"flags (MREMAP_FIXED, MREMAP_DONTUNMAP)",flags,-kEINVAL);
    if(!new_length)return -kEINVAL;
    const size_t old_size=round_up(old_length,kPage),new_size=round_up(new_length,kPage);
    if(!old_size)return unsupported_option(25,"old size 0 (a shared mapping's copy)",0,-kEINVAL);
    {
        std::lock_guard<std::mutex> guard(g_memory_lock);
        auto it=region_of(address);
        if(it==g_regions.end() || address+old_size>it->first+it->second.size)return -kEFAULT;
        if(it->second.view)return unsupported_option(25,"file mapping at",static_cast<int64_t>(address),-kEINVAL);
    }
    if(new_size==old_size)return static_cast<int64_t>(address);
    if(new_size<old_size){do_munmap(address+new_size,old_size-new_size,user_rsp);return static_cast<int64_t>(address);}
    if(!(flags&1))return -kENOMEM;
    const int64_t moved=do_mmap(0,new_size,kPROT_READ|kPROT_WRITE,0x02|kMAP_ANONYMOUS,-1,0);  // MAP_PRIVATE|MAP_ANONYMOUS
    if(moved<0)return moved;
    const uintptr_t to=static_cast<uintptr_t>(moved);DWORD last=PAGE_READWRITE;
    {
        std::lock_guard<std::mutex> guard(g_memory_lock);
        each_run(address,address+old_size,[&](uintptr_t at,size_t n,const MEMORY_BASIC_INFORMATION& mbi){
            void* target=reinterpret_cast<void*>(to+(at-address));
            if(mbi.State!=MEM_COMMIT){VirtualFree(target,n,MEM_DECOMMIT);last=PAGE_NOACCESS;return true;}  // never touched (PROT_NONE)
            const DWORD p=mbi.Protect&0xff;DWORD old;
            // Pages made inaccessible (PROT_NONE) keep their contents too: read them briefly.
            const bool hidden=p==PAGE_NOACCESS || p==PAGE_EXECUTE;DWORD saved=0;
            if(!hidden || VirtualProtect(reinterpret_cast<void*>(at),n,PAGE_READONLY,&saved)) {
                std::memcpy(target,reinterpret_cast<const void*>(at),n);
                if(hidden)VirtualProtect(reinterpret_cast<void*>(at),n,saved,&old);
            }
            VirtualProtect(target,n,mbi.Protect&~static_cast<DWORD>(PAGE_GUARD),&old);last=mbi.Protect&~static_cast<DWORD>(PAGE_GUARD);
            return true;
        });
        DWORD old;
        if(last==PAGE_NOACCESS)VirtualFree(reinterpret_cast<void*>(to+old_size),new_size-old_size,MEM_DECOMMIT);
        else VirtualProtect(reinterpret_cast<void*>(to+old_size),new_size-old_size,last,&old);
    }
    do_munmap(address,old_size,user_rsp);
    return static_cast<int64_t>(to);
}
int64_t do_mprotect(uintptr_t address,size_t length,int prot) {
    if(address&(kPage-1))return -kEINVAL;
    const uintptr_t end=address+round_up(length,kPage);
    {
        std::lock_guard<std::recursive_mutex> own(g_own_lock);
        for(const CodeImage& image:g_images) {
            const uintptr_t from=std::max(address,image.start),to=std::min(end,image.end);
            if(from>=to)continue;
            // The parts before and after it are other mappings (data segments, or none).
            if(address<from)if(const int64_t r=do_mprotect(address,from-address,prot))return r;
            if(const int64_t r=protect_own_code(image,from,to,prot))return r;
            return to<end?do_mprotect(to,end-to,prot):0;
        }
    }
    std::lock_guard<std::mutex> guard(g_memory_lock);
    bool ok=each_run(address,end,[&](uintptr_t at,size_t n,const MEMORY_BASIC_INFORMATION& mbi){
        if(mbi.State==MEM_FREE)return false;
        if(mbi.State==MEM_RESERVE)return prot==0 || VirtualAlloc(reinterpret_cast<void*>(at),n,MEM_COMMIT,protection(prot))!=nullptr;
        DWORD old;return VirtualProtect(reinterpret_cast<void*>(at),n,protection(prot),&old)!=0;
    });
    return ok?0:-kENOMEM;
}
int64_t do_madvise(uintptr_t address,size_t length,int64_t advice) {
    if(address&(kPage-1))return -kEINVAL;
    switch(advice) {
    case 0:case 1:case 2:case 3:case 8:case 12:case 13:case 14:case 15:case 16:case 17:case 20:case 21:return 0;  // hints (MADV_FREE may keep pages)
    case 4: {  // MADV_DONTNEED: private anonymous pages read back as zero
        std::lock_guard<std::mutex> guard(g_memory_lock);
        const uintptr_t end=address+round_up(length,kPage);
        each_run(address,end,[](uintptr_t at,size_t n,const MEMORY_BASIC_INFORMATION& mbi){
            if(mbi.State!=MEM_COMMIT || mbi.Type!=MEM_PRIVATE)return true;
            const DWORD prot=mbi.Protect;
            VirtualFree(reinterpret_cast<void*>(at),n,MEM_DECOMMIT);VirtualAlloc(reinterpret_cast<void*>(at),n,MEM_COMMIT,prot);return true;});
        return 0;
    }
    default:return unsupported_option(28,"advice",advice,-kEINVAL);
    }
}
int64_t do_fcntl(int64_t fd,int64_t cmd,int64_t arg) {
    Slot s=slot_of(fd);if(!valid(s))return -kEBADF;
    switch(cmd) {
    case 0:case 1030: {  // F_DUPFD, F_DUPFD_CLOEXEC
        if(arg<0)return -kEINVAL;
        std::lock_guard<std::mutex> guard(g_files_lock);
        for(size_t i=static_cast<size_t>(arg);i<kMaxFds;++i){if(i>=g_fds.size())g_fds.resize(i+1);
            if(!valid(g_fds[i])){g_fds[i]=s;g_fds[i].cloexec=cmd==1030;return static_cast<int64_t>(i);}}
        return -kEMFILE;
    }
    case 1:return s.cloexec?1:0;  // F_GETFD
    case 2:{std::lock_guard<std::mutex> guard(g_files_lock);if(static_cast<size_t>(fd)<g_fds.size())g_fds[fd].cloexec=arg&1;return 0;}  // F_SETFD
    case 3:return s.standard>=0?(s.standard==0?0:kO_WRONLY):s.file->status;  // F_GETFL
    case 4:if(s.file){s.file->status=(s.file->status&kO_ACCMODE)|static_cast<int>(arg&(kO_APPEND|kO_NONBLOCK));notify_ready();}return 0;  // F_SETFL
    case 5:case 6:case 7:case 36:case 37:case 38:return do_lock(fd,cmd,ptr<LinuxFlock>(arg));  // F_GETLK/SETLK/SETLKW, F_OFD_*
    case 1032:  // F_GETPIPE_SZ
        if(!s.file || s.file->kind!=Kind::channel)return -kEBADF;
        return static_cast<int64_t>(s.file->channel->capacity);
    case 1031: {  // F_SETPIPE_SZ: rounded up to a power of two pages, at most /proc/sys/fs/pipe-max-size (1 MiB)
        if(!s.file || s.file->kind!=Kind::channel)return -kEBADF;
        if(arg<=0 || arg>(1<<20))return arg>(1<<20)?-kEPERM:-kEINVAL;
        size_t size=4096;while(size<static_cast<size_t>(arg))size*=2;
        std::lock_guard<std::mutex> guard(s.file->channel->lock);
        if(s.file->channel->bytes[0]>size)return -kEBUSY;
        s.file->channel->capacity=size;return static_cast<int64_t>(size);
    }
    case 1034:return s.file && s.file->memory>=0?seals_of(*s.file):-kEINVAL;  // F_GET_SEALS
    case 1033:  // F_ADD_SEALS. (F_SEAL_WRITE does not look for writable mappings that are still there: EBUSY on Linux.)
        if(!s.file || s.file->memory<0 || (arg&~int64_t{0x3f}))return -kEINVAL;
        if((s.file->status&kO_ACCMODE)==0 || (s.file->seals&kSealSeal))return -kEPERM;
        s.file->seals|=static_cast<int>(arg);
        if(arg&(kSealWrite|kSealFutureWrite))s.file->memory&=~kPROT_WRITE;
        return 0;
    default:{char what[32];std::snprintf(what,sizeof what,"cmd=%lld",cmd);return unimplemented(72,what);}
    }
}
struct LinuxUtsname {char sysname[65],nodename[65],release[65],version[65],machine[65],domainname[65];};
struct LinuxSysinfo {int64_t uptime;uint64_t loads[3],totalram,freeram,sharedram,bufferram,totalswap,freeswap;uint16_t procs,pad;uint64_t totalhigh,freehigh;uint32_t mem_unit;char f[4];};
struct LinuxRlimit {uint64_t cur,max;};
struct LinuxRusage {LinuxTimeval utime,stime;int64_t rest[14];};
int64_t do_prlimit(int64_t pid,int64_t resource,const LinuxRlimit* set,LinuxRlimit* old) {
    if(pid!=0 && pid!=static_cast<int64_t>(GetCurrentProcessId()))return -kEPERM;
    if(resource<0 || resource>15)return -kEINVAL;
    const uint64_t inf=~0ull;LinuxRlimit value{inf,inf};
    if(resource==3)value={8u<<20,inf};          // RLIMIT_STACK
    else if(resource==7)value={32768,32768};    // RLIMIT_NOFILE
    else if(resource==4)value={0,inf};          // RLIMIT_CORE
    else if(resource==8)value={64u<<10,64u<<10};  // RLIMIT_MEMLOCK
    else if(resource==6)value={16384,16384};    // RLIMIT_NPROC
    else if(resource==14)value={0,0};           // RLIMIT_RTPRIO
    if(old && !app_writes(old,sizeof *old))return -kEFAULT;
    if(old)*old=value;
    if(set)return unsupported_option(302,"setting resource",resource,-kEPERM);
    return 0;
}
int64_t do_prctl(int64_t option,int64_t a2,int64_t a3,int64_t a4,int64_t a5) {
    (void)a4;(void)a5;
    switch(option) {
    case 15: {  // PR_SET_NAME
        if(!a2)return -kEFAULT;
        std::strncpy(t_name,ptr<const char>(a2),15);t_name[15]=0;
        wchar_t wide[16];MultiByteToWideChar(CP_UTF8,0,t_name,-1,wide,16);
        using Describe=HRESULT (WINAPI*)(HANDLE,PCWSTR);
        static const auto describe=reinterpret_cast<Describe>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"SetThreadDescription")));
        if(describe)describe(GetCurrentThread(),wide);
        return 0;
    }
    case 16:if(!a2)return -kEFAULT;std::memcpy(ptr<char>(a2),t_name,16);return 0;  // PR_GET_NAME
    case 3:return 1;   // PR_GET_DUMPABLE
    case 4:return 0;   // PR_SET_DUMPABLE (no core dumps either way)
    case 0x53564d41:return unsupported_option(157,"PR_SET_VMA",a2,-kEINVAL);  // a kernel without CONFIG_ANON_VMA_NAME
    default:{char what[32];std::snprintf(what,sizeof what,"option=%lld",option);(void)a3;return unimplemented(157,what);}
    }
}
int64_t dispatch(SyscallFrame* f) {
    const int64_t nr=f->nr,a1=f->rdi,a2=f->rsi,a3=f->rdx,a4=f->r10,a5=f->r8,a6=f->r9;
    const uint64_t user_rsp=user_rsp_of(f);
    switch(nr) {
    // ---- files
    case 0:return rw(a1,ptr<void>(a2),static_cast<size_t>(a3),false,nullptr);
    case 1:return rw(a1,ptr<void>(a2),static_cast<size_t>(a3),true,nullptr);
    case 17:{int64_t o=a4;return rw(a1,ptr<void>(a2),static_cast<size_t>(a3),false,&o);}
    case 18:{int64_t o=a4;return rw(a1,ptr<void>(a2),static_cast<size_t>(a3),true,&o);}
    case 19:return vector_rw(a1,ptr<const IoVec>(a2),a3,false,nullptr);
    case 20:return vector_rw(a1,ptr<const IoVec>(a2),a3,true,nullptr);
    case 295:{int64_t o=a4;return vector_rw(a1,ptr<const IoVec>(a2),a3,false,&o);}
    case 296:{int64_t o=a4;return vector_rw(a1,ptr<const IoVec>(a2),a3,true,&o);}
    case 3: {  // close
        if(static_cast<int32_t>(a1)>=kJavaFiles) {  // Java's file, detached for this code
            static const auto close_java=javacore_function<bool (*)(int32_t)>("AndroDosGuestCloseFile");
            return close_java && close_java(static_cast<int32_t>(a1))?0:-kEBADF;
        }
        std::shared_ptr<File> held;
        {std::lock_guard<std::mutex> guard(g_files_lock);init_fds();
         if(a1<0 || static_cast<size_t>(a1)>=g_fds.size() || !valid(g_fds[a1]))return -kEBADF;
         held=std::move(g_fds[a1].file);g_fds[a1]=Slot{};}
        if(held)release_posix_locks(*held);
        return 0;
    }
    case 8: {  // lseek
        Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
        if(s.standard>=0 || s.file->pipe)return -kESPIPE;
        if(s.file->kind==Kind::device && s.file->device==kPropertyDevice) {
            std::lock_guard<std::mutex> guard(s.file->position);
            const int64_t base=a3==0?0:a3==1?static_cast<int64_t>(s.file->device_offset):a3==2?static_cast<int64_t>(property_area().size):-1;
            if(base<0 || base+a2<0)return -kEINVAL;
            s.file->device_offset=static_cast<uint64_t>(base+a2);return base+a2;
        }
        if(s.file->kind==Kind::device && s.file->device==kProcDevice) {
            std::lock_guard<std::mutex> guard(s.file->position);
            const int64_t base=a3==0?0:a3==1?static_cast<int64_t>(s.file->device_offset):-1;  // procfs has no end to seek from
            if(base<0 || base+a2<0)return -kEINVAL;
            s.file->device_offset=static_cast<uint64_t>(base+a2);return base+a2;
        }
        if(s.file->kind==Kind::device)return 0;
        if(s.file->kind!=Kind::file)return -kESPIPE;
        const DWORD method=a3==0?FILE_BEGIN:a3==1?FILE_CURRENT:a3==2?FILE_END:0xffffffff;
        if(method==0xffffffff)return -kEINVAL;
        if(s.file->directory){if(a2==0 && a3==0){std::lock_guard<std::mutex> g(s.file->position);s.file->next=0;s.file->listed=false;s.file->listing.clear();return 0;}return -kEINVAL;}
        std::lock_guard<std::mutex> guard(s.file->position);
        LARGE_INTEGER move;move.QuadPart=a2;LARGE_INTEGER at{};
        if(!SetFilePointerEx(s.file->handle,move,&at,method))return -linux_error(GetLastError());
        return static_cast<int64_t>(at.QuadPart);
    }
    case 5:return do_stat_path(a1,"",ptr<LinuxStat>(a2),0x1000);  // fstat
    case 137: {  // statfs
        std::wstring host;if(int64_t r=resolve(-100,ptr<const char>(a1),host))return r;
        HANDLE handle=CreateFileW(host.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        if(handle==INVALID_HANDLE_VALUE)return -linux_error(GetLastError());
        const int64_t result=statfs_handle(handle,ptr<LinuxStatfs>(a2));CloseHandle(handle);return result;
    }
    case 138: {  // fstatfs
        Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
        if(!s.file || s.file->kind!=Kind::file)return unsupported_option(138,"descriptor kind",0,-kEINVAL);
        return statfs_handle(s.file->handle,ptr<LinuxStatfs>(a2));
    }
    // Extended attributes: the guest's file systems keep none. A name is
    // looked up (ENOENT for a missing file), then reading an attribute finds
    // none (ENODATA), listing gives an empty list, and setting or removing
    // one is not supported (EOPNOTSUPP), as on a file system without them.
    case 191:case 192:case 194:case 195:case 188:case 189:case 197:case 198: {  // getxattr lgetxattr listxattr llistxattr setxattr lsetxattr removexattr lremovexattr
        std::wstring host;if(int64_t r=resolve(-100,ptr<const char>(a1),host))return r;
        if(GetFileAttributesW(host.c_str())==INVALID_FILE_ATTRIBUTES)return -linux_error(GetLastError());
        return nr==191 || nr==192?-kENODATA:nr==194 || nr==195?0:-kEOPNOTSUPP;
    }
    case 193:case 196:case 190:case 199: {  // fgetxattr flistxattr fsetxattr fremovexattr
        Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
        return nr==193?-kENODATA:nr==196?0:-kEOPNOTSUPP;
    }
    case 262:return do_stat_path(a1,ptr<const char>(a2),ptr<LinuxStat>(a3),a4);  // newfstatat
    case 257:return do_openat(a1,ptr<const char>(a2),a3,a4);
    case 217:return do_getdents(a1,ptr<uint8_t>(a2),static_cast<size_t>(a3));
    case 72:return do_fcntl(a1,a2,a3);
    case 73: {  // flock: a whole-file lock of the open file description, as an OFD record lock
        // of the whole file (F_OFD_SETLK(W), start 0, length 0) with the same owner rules;
        // LOCK_SH 1, LOCK_EX 2, LOCK_NB 4, LOCK_UN 8. Delta Chat's core locks its
        // account directory this way (matrix run 49305481314: 2000 ENOSYS retries).
        const int64_t op=a2&~4LL;const bool nonblocking=(a2&4)!=0;
        if(op!=1 && op!=2 && op!=8)return -kEINVAL;
        LinuxFlock l{};l.type=op==1?kF_RDLCK:op==2?kF_WRLCK:kF_UNLCK;l.whence=0;l.start=0;l.len=0;l.pid=0;
        const int64_t r=do_lock(a1,nonblocking?37:38,&l);
        return r==-kEACCES?-kEAGAIN:r;  // a held lock: EWOULDBLOCK (EAGAIN)
    }
    case 32:{Slot s=slot_of(a1);if(!valid(s))return -kEBADF;std::lock_guard<std::mutex> guard(g_files_lock);
        for(size_t i=0;i<kMaxFds;++i){if(i>=g_fds.size())g_fds.resize(i+1);if(!valid(g_fds[i])){g_fds[i]=s;g_fds[i].cloexec=false;return static_cast<int64_t>(i);}}
        return -kEMFILE;}
    case 292: {  // dup3
        if(a1==a2)return -kEINVAL;
        Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
        if(a2<0 || static_cast<size_t>(a2)>=kMaxFds)return -kEBADF;
        std::shared_ptr<File> replaced;
        {std::lock_guard<std::mutex> guard(g_files_lock);if(static_cast<size_t>(a2)>=g_fds.size())g_fds.resize(a2+1);
         replaced=g_fds[a2].file;g_fds[a2]=s;g_fds[a2].cloexec=a3&kO_CLOEXEC;}
        if(replaced && replaced!=s.file)release_posix_locks(*replaced);
        return a2;
    }
    case 259:return do_mknodat(a1,ptr<const char>(a2),a3);  // mknodat: FIFOs and regular files
    case 258: {  // mkdirat
        std::wstring host;if(int64_t r=resolve(a1,ptr<const char>(a2),host))return r;
        return CreateDirectoryW(host.c_str(),nullptr)?0:-linux_error(GetLastError());
    }
    case 263: {  // unlinkat
        std::wstring host;if(int64_t r=resolve(a1,ptr<const char>(a2),host))return r;
        if(a3&0x200)return RemoveDirectoryW(host.c_str())?0:-linux_error(GetLastError());
        const DWORD attributes=GetFileAttributesW(host.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_DIRECTORY))return -kEISDIR;
        if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_READONLY))SetFileAttributesW(host.c_str(),attributes&~FILE_ATTRIBUTE_READONLY);
        return DeleteFileW(host.c_str())?0:-linux_error(GetLastError());
    }
    case 316: {  // renameat2
        if(a5&~1L)return unsupported_option(316,"flags",a5,-kEINVAL);
        std::wstring from,to;if(int64_t r=resolve(a1,ptr<const char>(a2),from))return r;if(int64_t r=resolve(a3,ptr<const char>(a4),to))return r;
        return adr_java::replace_file(from,to,!(a5&1))?0:-linux_error(GetLastError());
    }
    case 269:case 439: {  // faccessat, faccessat2
        if(device_of(ptr<const char>(a2))==kProcDevice)return (a3&3)?-kEACCES:0;
        std::wstring host;if(int64_t r=resolve(a1,ptr<const char>(a2),host))return r;
        const DWORD attributes=GetFileAttributesW(host.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES)return -linux_error(GetLastError());
        if((a3&2) && (attributes&FILE_ATTRIBUTE_READONLY))return -kEACCES;
        return 0;
    }
    case 267: {  // readlinkat: /proc/self's links as Linux gives them, in guest names; no other symbolic links
        std::string guest;if(int64_t r=guest_name(a1,ptr<const char>(a2),guest))return r;
        std::string target;
        const int64_t link=proc_link(guest,target);
        if(link<0)return link;
        if(link>0) {
            if(a4<=0)return -kEINVAL;
            if(!a3)return -kEFAULT;
            const size_t n=std::min<size_t>(target.size(),static_cast<size_t>(a4));
            std::memcpy(ptr<char>(a3),target.data(),n);return static_cast<int64_t>(n);
        }
        std::wstring host;if(int64_t r=host_name(guest,host))return r;
        return GetFileAttributesW(host.c_str())==INVALID_FILE_ATTRIBUTES?-linux_error(GetLastError()):-kEINVAL;
    }
    case 77: {  // ftruncate
        Slot s=slot_of(a1);if(!s.file || s.file->directory)return -kEBADF;
        if(a2<0)return -kEINVAL;
        std::lock_guard<std::mutex> guard(s.file->position);
        if(!may_resize(*s.file,static_cast<uint64_t>(a2)))return -kEPERM;
        FILE_END_OF_FILE_INFO eof;eof.EndOfFile.QuadPart=a2;
        return SetFileInformationByHandle(s.file->handle,FileEndOfFileInfo,&eof,sizeof eof)?0:-linux_error(GetLastError());
    }
    case 319: {  // memfd_create(name, flags)
        // MFD_CLOEXEC, MFD_ALLOW_SEALING, MFD_NOEXEC_SEAL (which allows sealing too) and MFD_EXEC; no huge
        // pages: EINVAL, as by a kernel without them.
        const auto* name=ptr<const char>(a1);if(!name)return -kEFAULT;
        if(strnlen(name,250)>249 || (a2&~0x1bLL) || (a2&0x18)==0x18)return -kEINVAL;
        return memory_file(INVALID_HANDLE_VALUE,0,7,(a2&1)!=0,(a2&8)?kSealExec:(a2&2)?0:kSealSeal);
    }
    case 285: {  // fallocate(fd, mode, offset, len)
        // Mode 0 reserves the range and extends the size to its end;
        // FALLOC_FL_KEEP_SIZE (1) only reserves (NTFS allocation beyond the
        // end of file). Hole punching, zeroing, collapsing and inserting
        // ranges are refused with EOPNOTSUPP, as by a file system without them.
        Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
        if(s.standard>=0 || s.file->pipe)return -kESPIPE;
        if(s.file->kind!=Kind::file || s.file->directory)return s.file->directory?-kEISDIR:-kENODEV;
        if(a3<0 || a4<=0)return -kEINVAL;
        if(a2&~int64_t{1})return -kEOPNOTSUPP;
        if(a3>INT64_MAX-a4)return -kEFBIG;
        const int64_t end=a3+a4;
        std::lock_guard<std::mutex> guard(s.file->position);
        FILE_STANDARD_INFO now{};
        if(!GetFileInformationByHandleEx(s.file->handle,FileStandardInfo,&now,sizeof now))return -linux_error(GetLastError());
        if(a2==0) {
            if(end<=now.EndOfFile.QuadPart)return 0;
            if(!may_resize(*s.file,static_cast<uint64_t>(end)))return -kEPERM;
            FILE_END_OF_FILE_INFO eof;eof.EndOfFile.QuadPart=end;
            return SetFileInformationByHandle(s.file->handle,FileEndOfFileInfo,&eof,sizeof eof)?0:-linux_error(GetLastError());
        }
        if(end<=now.AllocationSize.QuadPart)return 0;
        FILE_ALLOCATION_INFO reserve;reserve.AllocationSize.QuadPart=end;
        return SetFileInformationByHandle(s.file->handle,FileAllocationInfo,&reserve,sizeof reserve)?0:-linux_error(GetLastError());
    }
    case 76: {  // truncate
        std::wstring host;if(int64_t r=resolve(kATFdcwd,ptr<const char>(a1),host))return r;
        if(a2<0)return -kEINVAL;
        HANDLE h=open_host(host,GENERIC_WRITE,OPEN_EXISTING);if(h==INVALID_HANDLE_VALUE)return -linux_error(GetLastError());
        FILE_END_OF_FILE_INFO eof;eof.EndOfFile.QuadPart=a2;const BOOL ok=SetFileInformationByHandle(h,FileEndOfFileInfo,&eof,sizeof eof);const DWORD e=GetLastError();CloseHandle(h);
        return ok?0:-linux_error(e);
    }
    case 74:case 75:{Slot s=slot_of(a1);if(!valid(s))return -kEBADF;if(s.standard>=0 || s.file->kind!=Kind::file)return -kEINVAL;
        return FlushFileBuffers(s.file->handle)||s.file->directory?0:-linux_error(GetLastError());}
    case 16: {  // ioctl
        Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
        if(a2==0x5421){if(s.file){int v=0;std::memcpy(&v,ptr<int>(a3),4);s.file->status=v?(s.file->status|kO_NONBLOCK):(s.file->status&~kO_NONBLOCK);}return 0;}  // FIONBIO
        if(a2==0x5401)return -kENOTTY;  // TCGETS: nothing here is a terminal
        if(a2==0x541b && s.file) {  // FIONREAD: bytes ready to read
            int v=0;File& f=*s.file;
            if(f.channel){std::lock_guard<std::mutex> g(f.channel->lock);v=static_cast<int>(std::min<size_t>(f.channel->datagram && !f.channel->queue[f.side].empty()?f.channel->queue[f.side].front().size():f.channel->bytes[f.side],INT32_MAX));}
            else if(f.kind==Kind::socket){u_long n=0;if(ioctlsocket(f.sock,FIONREAD,&n)!=0)return -wsa_errno(WSAGetLastError());v=static_cast<int>(n);}
            else if(f.kind==Kind::file && !f.directory){LARGE_INTEGER size{},at{},zero{};std::lock_guard<std::mutex> g(f.position);GetFileSizeEx(f.handle,&size);SetFilePointerEx(f.handle,zero,&at,FILE_CURRENT);v=static_cast<int>(std::max<int64_t>(0,std::min<int64_t>(size.QuadPart-at.QuadPart,INT32_MAX)));}
            else if(f.notify){std::lock_guard<std::mutex> g(f.notify->queue->lock);v=static_cast<int>(std::min<size_t>(f.notify->queue->bytes,INT32_MAX));}
            else if(f.kind!=Kind::unix_socket)return -kENOTTY;
            if(!a3)return -kEFAULT;
            std::memcpy(ptr<int>(a3),&v,4);return 0;
        }
        return unsupported_option(16,"request",a2,-kENOTTY);
    }
    case 79: {  // getcwd: "/" in an app process, until native code changes it
        if(!a1)return -kEFAULT;
        std::string cwd=working_directory();if(cwd.empty())cwd="/";
        if(static_cast<uint64_t>(a2)<cwd.size()+1)return -kERANGE;
        std::memcpy(ptr<char>(a1),cwd.c_str(),cwd.size()+1);return static_cast<int64_t>(cwd.size())+1;
    }
    case 80:case 81: {  // chdir, fchdir
        std::string guest;
        if(nr==80) {
            std::wstring host;if(int64_t r=resolve(kATFdcwd,ptr<const char>(a1),host,&guest))return r;
            const DWORD attributes=GetFileAttributesW(host.c_str());
            if(attributes==INVALID_FILE_ATTRIBUTES)return -linux_error(GetLastError());
            if(!(attributes&FILE_ATTRIBUTE_DIRECTORY))return -kENOTDIR;
        } else {
            Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
            if(!s.file || !s.file->directory)return -kENOTDIR;
            guest=s.file->guest;
        }
        std::lock_guard<std::mutex> guard(g_cwd_lock);g_cwd=normal_path(guest);return 0;
    }
    case 95:return g_umask.exchange(static_cast<uint32_t>(a1&0777));
    case 293:case 22: {  // pipe2, pipe: an in-process channel (64 KiB, as Linux's default pipe)
        const int64_t flags=nr==22?0:a2;
        if(flags&~static_cast<int64_t>(kO_NONBLOCK|kO_CLOEXEC|0x4000 /*O_DIRECT*/))return -kEINVAL;
        if(flags&0x4000)return unsupported_option(293,"O_DIRECT (packet pipes)",flags,-kEINVAL);
        if(!a1)return -kEFAULT;
        auto c=std::make_shared<Channel>();
        auto fr=std::make_shared<File>();fr->kind=Kind::channel;fr->channel=c;fr->side=0;fr->pipe=true;fr->status=0|static_cast<int>(flags&kO_NONBLOCK);
        auto fw=std::make_shared<File>();fw->kind=Kind::channel;fw->channel=c;fw->side=1;fw->pipe=true;fw->status=kO_WRONLY|static_cast<int>(flags&kO_NONBLOCK);
        const int64_t x=install(fr,flags&kO_CLOEXEC);if(x<0)return x;
        const int64_t y=install(fw,flags&kO_CLOEXEC);if(y<0){std::lock_guard<std::mutex> g(g_files_lock);g_fds[x]=Slot{};return y;}
        int* out=ptr<int>(a1);out[0]=static_cast<int>(x);out[1]=static_cast<int>(y);return 0;
    }
    case 290:case 284: {  // eventfd2, eventfd
        const int64_t flags=nr==284?0:a2;
        if(flags&~static_cast<int64_t>(kO_NONBLOCK|kO_CLOEXEC|1 /*EFD_SEMAPHORE*/))return -kEINVAL;
        auto f=std::make_shared<File>();f->kind=Kind::counter;f->status=kO_RDWR|static_cast<int>(flags&kO_NONBLOCK);
        f->counter=std::make_shared<Counter>();f->counter->value=static_cast<uint32_t>(a1);f->counter->semaphore=flags&1;
        return install(f,flags&kO_CLOEXEC);
    }
    // ---- sockets
    case 41:return do_socket(a1,a2,a3);
    case 42:return do_connect(a1,ptr<const void>(a2),static_cast<uint64_t>(static_cast<uint32_t>(a3)));
    case 43:return do_accept(a1,ptr<void>(a2),ptr<uint32_t>(a3),0);
    case 288:return do_accept(a1,ptr<void>(a2),ptr<uint32_t>(a3),a4);
    case 44:return do_sendto(a1,ptr<const void>(a2),static_cast<uint64_t>(a3),a4,ptr<const void>(a5),static_cast<uint64_t>(static_cast<uint32_t>(a6)),44);
    case 45:return do_recvfrom(a1,ptr<void>(a2),static_cast<uint64_t>(a3),a4,ptr<void>(a5),ptr<uint32_t>(a6));
    case 46:return do_sendmsg(a1,ptr<const LinuxMsghdr>(a2),a3,46);
    case 47:return do_recvmsg(a1,ptr<LinuxMsghdr>(a2),a3);
    case 307:return do_sendmmsg(a1,ptr<LinuxMmsghdr>(a2),static_cast<uint32_t>(a3),a4);
    case 299:return do_recvmmsg(a1,ptr<LinuxMmsghdr>(a2),static_cast<uint32_t>(a3),a4,ptr<const LinuxTimespec>(a5));
    case 48:return do_shutdown(a1,a2);
    case 49:return do_bind(a1,ptr<const void>(a2),static_cast<uint64_t>(static_cast<uint32_t>(a3)));
    case 50:return do_listen(a1,static_cast<int32_t>(a2));
    case 51:return do_name(a1,ptr<void>(a2),ptr<uint32_t>(a3),false);
    case 52:return do_name(a1,ptr<void>(a2),ptr<uint32_t>(a3),true);
    case 53:return do_socketpair(a1,a2,a3,ptr<int>(a4));
    case 54:return do_setsockopt(a1,a2,a3,ptr<const void>(a4),static_cast<uint64_t>(static_cast<uint32_t>(a5)));
    case 55:return do_getsockopt(a1,a2,a3,ptr<void>(a4),ptr<uint32_t>(a5));
    // ---- readiness
    case 7: {  // poll
        LinuxTimespec t{a3/1000,(a3%1000)*1000000};
        return do_ppoll(ptr<LinuxPollfd>(a1),static_cast<uint64_t>(a2),static_cast<int32_t>(a3)<0?nullptr:&t,nullptr);
    }
    case 271: {  // ppoll (the kernel checks the size of the signal mask)
        if(a4 && a5!=8)return -kEINVAL;
        return do_ppoll(ptr<LinuxPollfd>(a1),static_cast<uint64_t>(a2),ptr<const LinuxTimespec>(a3),ptr<const uint64_t>(a4));
    }
    case 23: {  // select: a struct timeval
        const auto* tv=ptr<LinuxTimeval>(a5);LinuxTimespec t{};
        if(tv){if(tv->sec<0 || tv->usec<0 || tv->usec>=1000000)return -kEINVAL;t={tv->sec,tv->usec*1000};}
        return do_pselect(a1,ptr<uint64_t>(a2),ptr<uint64_t>(a3),ptr<uint64_t>(a4),tv?&t:nullptr,nullptr);
    }
    case 270: {  // pselect6: the last argument is {const sigset_t*, size_t}
        const uint64_t* mask=nullptr;
        if(a6){const auto* pair=ptr<const uint64_t>(a6);if(pair[0]){if(pair[1]!=8)return -kEINVAL;mask=reinterpret_cast<const uint64_t*>(pair[0]);}}
        return do_pselect(a1,ptr<uint64_t>(a2),ptr<uint64_t>(a3),ptr<uint64_t>(a4),ptr<const LinuxTimespec>(a5),mask);
    }
    case 294:return notify_init(a1);  // inotify_init1
    case 253:return notify_init(0);   // inotify_init
    case 254: {  // inotify_add_watch
        if(!a2)return -kEFAULT;
        return notify_add(a1,ptr<const char>(a2),static_cast<uint32_t>(a3));
    }
    case 255:return notify_remove(a1,static_cast<int32_t>(a2));
    case 291:return do_epoll_create(a1);
    case 283: {  // timerfd_create(clockid, flags)
        if(a1!=0 && a1!=1 && a1!=7 && a1!=8 && a1!=9)return -kEINVAL;  // REALTIME, MONOTONIC, BOOTTIME (and their _ALARM forms)
        if(a2&~static_cast<int64_t>(kO_NONBLOCK|kO_CLOEXEC))return -kEINVAL;
        auto f=std::make_shared<File>();f->kind=Kind::timer;f->status=static_cast<int>(a2&kO_NONBLOCK);
        f->timer=std::make_shared<Timer>();f->timer->clock=a1==8?0:a1==9?7:static_cast<int>(a1);
        f->timer->wake=CreateThreadpoolTimer(timer_wakes,f->timer.get(),nullptr);
        if(!f->timer->wake)return -kENOMEM;
        return install(std::move(f),a2&kO_CLOEXEC);
    }
    case 286:case 287: {  // timerfd_settime(fd, flags, new, old), timerfd_gettime(fd, cur)
        Slot t=slot_of(a1);if(!valid(t))return -kEBADF;
        if(!t.file || t.file->kind!=Kind::timer)return -kEINVAL;
        Timer& timer=*t.file->timer;
        auto* current=ptr<LinuxItimerspec>(nr==287?a2:a4);
        const auto* value=nr==286?ptr<const LinuxItimerspec>(a3):nullptr;
        if(nr==286) {
            if(!value)return -kEFAULT;
            if(a2&~3L)return -kEINVAL;  // TFD_TIMER_ABSTIME, TFD_TIMER_CANCEL_ON_SET
        }
        return timer_program(timer,a2,value,current);
    }
    case 213:return a1<=0?-kEINVAL:do_epoll_create(0);  // epoll_create (the size is a hint above 0)
    case 233:return do_epoll_ctl(a1,a2,a3,ptr<const LinuxEpollEvent>(a4));
    case 232:return do_epoll_wait(a1,ptr<LinuxEpollEvent>(a2),static_cast<int32_t>(a3),static_cast<int32_t>(a4)<0?-1:static_cast<int64_t>(static_cast<int32_t>(a4))*1000000,nullptr);
    case 281: {  // epoll_pwait
        if(a5 && a6!=8)return -kEINVAL;
        return do_epoll_wait(a1,ptr<LinuxEpollEvent>(a2),static_cast<int32_t>(a3),static_cast<int32_t>(a4)<0?-1:static_cast<int64_t>(static_cast<int32_t>(a4))*1000000,ptr<const uint64_t>(a5));
    }
    case 441: {  // epoll_pwait2: a timespec
        if(a5 && a6!=8)return -kEINVAL;
        const auto* t=ptr<const LinuxTimespec>(a4);
        if(t && (t->sec<0 || t->nsec<0 || t->nsec>=1000000000))return -kEINVAL;
        return do_epoll_wait(a1,ptr<LinuxEpollEvent>(a2),static_cast<int32_t>(a3),t?to_ns(*t):-1,ptr<const uint64_t>(a5));
    }
    // ---- permissions: the write bit is Windows' read-only attribute (as at open with O_CREAT)
    case 91: {  // fchmod
        Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
        if(!s.file || s.file->kind!=Kind::file)return 0;
        std::wstring host;if(int64_t r=host_name(s.file->guest,host))return r;
        const DWORD attributes=GetFileAttributesW(host.c_str());if(attributes==INVALID_FILE_ATTRIBUTES)return -linux_error(GetLastError());
        if(attributes&FILE_ATTRIBUTE_DIRECTORY)return 0;
        return SetFileAttributesW(host.c_str(),(a2&0222)?(attributes&~FILE_ATTRIBUTE_READONLY):(attributes|FILE_ATTRIBUTE_READONLY))?0:-linux_error(GetLastError());
    }
    case 268: {  // fchmodat
        if(a4&~0x100L)return -kEINVAL;
        std::wstring host;if(int64_t r=resolve(a1,ptr<const char>(a2),host))return r;
        const DWORD attributes=GetFileAttributesW(host.c_str());if(attributes==INVALID_FILE_ATTRIBUTES)return -linux_error(GetLastError());
        if(attributes&FILE_ATTRIBUTE_DIRECTORY)return 0;
        return SetFileAttributesW(host.c_str(),(a3&0222)?(attributes&~FILE_ATTRIBUTE_READONLY):(attributes|FILE_ATTRIBUTE_READONLY))?0:-linux_error(GetLastError());
    }
    case 280: {  // utimensat, and with no path futimens: the times of a file's last reading and writing
        if(a4&~0x1100L)return -kEINVAL;
        const auto* times=ptr<const LinuxTimespec>(a3);const LinuxTimespec now=realtime();FILETIME set[2]{};bool change[2]{true,true};
        for(int i=0;i<2;++i) {
            const LinuxTimespec wanted=times?times[i]:now;constexpr int64_t kNow=0x3fffffff,kOmit=0x3ffffffe;
            if(times && wanted.nsec==kOmit){change[i]=false;continue;}
            const LinuxTimespec at=times && wanted.nsec==kNow?now:wanted;
            if(at.nsec<0 || at.nsec>999999999)return -kEINVAL;
            if(at.sec<=-11644473600 || at.sec>900000000000)return -kEINVAL;  // what a FILETIME holds
            const uint64_t v=static_cast<uint64_t>(at.sec*10000000+at.nsec/100+116444736000000000);
            set[i].dwLowDateTime=static_cast<DWORD>(v);set[i].dwHighDateTime=static_cast<DWORD>(v>>32);
        }
        HANDLE h=INVALID_HANDLE_VALUE;
        if(a2) {
            std::wstring host;if(int64_t r=resolve(a1,ptr<const char>(a2),host))return r;
            h=open_host(host,FILE_WRITE_ATTRIBUTES,OPEN_EXISTING);
        } else {
            Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
            if(!s.file || s.file->kind!=Kind::file || s.file->handle==INVALID_HANDLE_VALUE)return 0;  // pipes, sockets and devices keep no times here
            h=ReOpenFile(s.file->handle,FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,FILE_FLAG_BACKUP_SEMANTICS);
        }
        if(h==INVALID_HANDLE_VALUE)return -linux_error(GetLastError());
        const BOOL ok=!change[0] && !change[1]?TRUE:SetFileTime(h,nullptr,change[0]?&set[0]:nullptr,change[1]?&set[1]:nullptr);const DWORD e=GetLastError();CloseHandle(h);
        return ok?0:-linux_error(e);
    }
    // ---- memory
    case 9:return do_mmap(static_cast<uintptr_t>(a1),static_cast<size_t>(a2),static_cast<int>(a3),static_cast<int>(a4),a5,a6);
    case 11:return do_munmap(static_cast<uintptr_t>(a1),static_cast<size_t>(a2),user_rsp);
    case 10:return do_mprotect(static_cast<uintptr_t>(a1),static_cast<size_t>(a2),static_cast<int>(a3));
    case 25:return do_mremap(static_cast<uintptr_t>(a1),static_cast<size_t>(a2),static_cast<size_t>(a3),a4,user_rsp);
    case 28:return do_madvise(static_cast<uintptr_t>(a1),static_cast<size_t>(a2),a3);
    case 26:return 0;  // msync: file views are written back by the system cache
    // ---- threads, futex, scheduling
    case 202:return futex(ptr<uint32_t>(a1),a2,static_cast<uint32_t>(a3),ptr<const LinuxTimespec>(a4),ptr<uint32_t>(a5),static_cast<uint32_t>(a6));
    case 56:return do_clone(static_cast<uint64_t>(a1),static_cast<uint64_t>(a2),ptr<int>(a3),ptr<int>(a4),ptr<void>(a5),f->resume);
    case 186:return static_cast<int64_t>(GetCurrentThreadId());
    case 218:if(t_record)t_record->clear_tid=ptr<int>(a1);return static_cast<int64_t>(GetCurrentThreadId());  // set_tid_address
    case 24:SwitchToThread();return 0;
    case 309:{if(a1)*ptr<unsigned>(a1)=GetCurrentProcessorNumber();if(a2)*ptr<unsigned>(a2)=0;return 0;}  // getcpu
    case 204: {  // sched_getaffinity
        if(a2<8)return -kEINVAL;
        const DWORD n=GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);uint64_t mask=n>=64?~0ull:((1ull<<n)-1);
        std::memset(ptr<void>(a3),0,static_cast<size_t>(a2));std::memcpy(ptr<void>(a3),&mask,8);return 8;
    }
    case 203:return unsupported_option(203,"pid",a1,-kEPERM);  // sched_setaffinity
    case 145:return 0;            // sched_getscheduler: SCHED_OTHER
    case 143:if(a2)*ptr<int>(a2)=0;return 0;  // sched_getparam
    case 144:{const int prio=a3?*ptr<int>(a3):0;return a2==0 && prio==0?0:unsupported_option(144,"policy",a2,-kEPERM);}  // sched_setscheduler
    case 142:{const int prio=a2?*ptr<int>(a2):0;return prio==0?0:unsupported_option(142,"priority",prio,-kEINVAL);}
    case 146:case 147:return (a1==0 || a1==3 || a1==5)?0:(a1==1 || a1==2)?(nr==146?99:1):-kEINVAL;
    case 140:return 20;   // getpriority: the kernel returns 20 - nice; nice 0
    case 141:return unsupported_option(141,"nice",a3,-kEACCES);
    case 158:  // arch_prctl
        if(a1==0x1002){set_thread_pointer(ptr<void>(a2));return 0;}            // ARCH_SET_FS: the thread pointer slot
        if(a1==0x1003){*ptr<uint64_t>(a2)=reinterpret_cast<uint64_t>(thread_pointer());return 0;}  // ARCH_GET_FS
        return unsupported_option(158,"code",a1,-kEINVAL);
    case 60: {  // exit: the calling thread ends
        if(t_record){t_record->exit_status=static_cast<int>(a1);end_thread();adr_bionic_switch_stack(t_record->windows_rsp,&finish_child,t_record);}
        logf("ANDRODOS_BIONIC exit(%lld) on a thread AndroDos did not create through clone: the thread ends",a1);
        set_thread_pointer(nullptr);ExitThread(static_cast<DWORD>(a1));
    }
    case 231:  // exit_group: the process ends
        logf("ANDRODOS_BIONIC exit_group(%lld): the app process ends",a1);
        AndroDosPrintFrameStatsAtExit();  // the activity host's end-of-run report, which it never reaches now
        AndroDosAppProcessExit(static_cast<int>(a1&0xff));  // the engine's report of the run, written before the end
        TerminateProcess(GetCurrentProcess(),static_cast<UINT>(a1&0xff));for(;;)Sleep(INFINITE);
    case 61:case 247:return -kECHILD;  // wait4, waitid: an app process has no children here
    // ---- time
    // Kept out of the page file, as far as the process may (Windows' working set limit, as RLIMIT_MEMLOCK).
    case 149:return !a2 || VirtualLock(ptr<void>(a1),static_cast<SIZE_T>(a2))?0:-kENOMEM;
    case 150:return !a2 || VirtualUnlock(ptr<void>(a1),static_cast<SIZE_T>(a2)) || GetLastError()==ERROR_NOT_LOCKED?0:-kENOMEM;
    case 228:{LinuxTimespec t;if(int64_t r=clock_now(a1,t))return r;if(!a2)return -kEFAULT;*ptr<LinuxTimespec>(a2)=t;return 0;}
    case 229: {  // clock_getres
        LinuxTimespec t;if(int64_t r=clock_now(a1,t))return r;
        if(a2)*ptr<LinuxTimespec>(a2)={0,a1==5||a1==6?4000000:1};return 0;
    }
    case 96:{if(a1){LinuxTimespec t=realtime();*ptr<LinuxTimeval>(a1)={t.sec,t.nsec/1000};}if(a2)std::memset(ptr<void>(a2),0,8);return 0;}
    case 35: {  // nanosleep
        const auto* req=ptr<const LinuxTimespec>(a1);if(!req)return -kEFAULT;
        if(req->nsec<0 || req->nsec>=1000000000 || req->sec<0)return -kEINVAL;
        sleep_app(to_ns(*req),ptr<LinuxTimespec>(a2));return 0;
    }
    case 230: {  // clock_nanosleep
        const auto* req=ptr<const LinuxTimespec>(a3);if(!req)return -kEFAULT;
        if(req->nsec<0 || req->nsec>=1000000000)return -kEINVAL;
        LinuxTimespec now;if(int64_t r=clock_now(a1,now))return r;
        int64_t ns=to_ns(*req);if(a2&1)ns-=to_ns(now);  // TIMER_ABSTIME
        sleep_app(ns,(a2&1)?nullptr:ptr<LinuxTimespec>(a4));return 0;
    }
    case 98: {  // getrusage
        if(!app_writes(ptr<void>(a2),sizeof(LinuxRusage)))return -kEFAULT;
        LinuxRusage* u=ptr<LinuxRusage>(a2);std::memset(u,0,sizeof *u);
        FILETIME c,e,k,us;const BOOL ok=a1==1?GetThreadTimes(GetCurrentThread(),&c,&e,&k,&us):GetProcessTimes(GetCurrentProcess(),&c,&e,&k,&us);
        if(ok){auto tv=[](const FILETIME& t){const uint64_t v=(static_cast<uint64_t>(t.dwHighDateTime)<<32)|t.dwLowDateTime;return LinuxTimeval{static_cast<int64_t>(v/10000000),static_cast<int64_t>((v%10000000)/10)};};
            u->utime=tv(us);u->stime=tv(k);}
        return 0;
    }
    // ---- identity, process, system
    case 39:return static_cast<int64_t>(GetCurrentProcessId());
    case 110:return 1;  // getppid: the zygote's place is taken by the engine; Android reports the zygote's pid
    case 102:case 104:case 107:case 108:return kAppUid;
    case 118:case 120:{for(int64_t a:{a1,a2,a3})if(a)*ptr<uint32_t>(a)=kAppUid;return 0;}  // getresuid, getresgid
    case 115:return 0;  // getgroups: none
    case 121:case 124:return static_cast<int64_t>(GetCurrentProcessId());  // getpgid, getsid
    case 105:case 106:case 113:case 114:case 116:case 117:case 119:case 109:case 112:case 122:case 123:
        return unsupported_option(nr,"changing the process's identity, value",a1,-kEPERM);
    case 63: {  // uname
        if(!app_writes(ptr<void>(a1),sizeof(LinuxUtsname)))return -kEFAULT;
        auto* u=ptr<LinuxUtsname>(a1);std::memset(u,0,sizeof *u);
        std::strcpy(u->sysname,"Linux");std::strcpy(u->nodename,"localhost");std::strcpy(u->release,"6.6.0-androdos");
        std::strcpy(u->version,"#1 SMP PREEMPT");std::strcpy(u->machine,"x86_64");std::strcpy(u->domainname,"(none)");return 0;
    }
    case 99: {  // sysinfo
        if(!app_writes(ptr<void>(a1),sizeof(LinuxSysinfo)))return -kEFAULT;
        auto* s=ptr<LinuxSysinfo>(a1);std::memset(s,0,sizeof *s);
        MEMORYSTATUSEX m{};m.dwLength=sizeof m;GlobalMemoryStatusEx(&m);
        s->uptime=static_cast<int64_t>(GetTickCount64()/1000);s->totalram=m.ullTotalPhys;s->freeram=m.ullAvailPhys;
        s->totalswap=m.ullTotalPageFile>m.ullTotalPhys?m.ullTotalPageFile-m.ullTotalPhys:0;s->freeswap=m.ullAvailPageFile>m.ullAvailPhys?m.ullAvailPageFile-m.ullAvailPhys:0;
        s->procs=1;s->mem_unit=1;return 0;
    }
    case 302:return do_prlimit(a1,a2,ptr<const LinuxRlimit>(a3),ptr<LinuxRlimit>(a4));
    case 97:return do_prlimit(0,a1,nullptr,ptr<LinuxRlimit>(a2));
    case 160:return do_prlimit(0,a1,ptr<const LinuxRlimit>(a2),nullptr);
    case 157:return do_prctl(a1,a2,a3,a4,a5);
    case 318: {  // getrandom
        if(a3&~7L)return -kEINVAL;
        auto* p=ptr<uint8_t>(a1);size_t n=static_cast<size_t>(a2);if(n>33554431)n=33554431;
        for(size_t i=0;i<n;) {unsigned v=0;if(rand_s(&v))return i?static_cast<int64_t>(i):-kEAGAIN;const size_t k=std::min<size_t>(4,n-i);std::memcpy(p+i,&v,k);i+=k;}
        return static_cast<int64_t>(n);
    }
    // ---- signals
    case 13: {  // rt_sigaction
        if(a1<1 || a1>64 || a4!=8)return -kEINVAL;
        if((a1==9 || a1==19) && a2)return -kEINVAL;  // SIGKILL, SIGSTOP
        KernelSigaction next{};if(a2)next=*ptr<const KernelSigaction>(a2);
        std::lock_guard<std::mutex> guard(g_signal_lock);
        if(a3)*ptr<KernelSigaction>(a3)=g_actions[a1];
        if(a2){g_actions[a1]=next;if(next.handler==1)t_pending&=~sigbit(a1);}  // setting SIG_IGN discards a pending signal
        return 0;
    }
    case 14: {  // rt_sigprocmask (pending signals it unblocks are delivered as the call ends)
        if(a4!=8)return -kEINVAL;
        const uint64_t old=t_sigmask;
        if(a2) {
            const uint64_t set=*ptr<const uint64_t>(a2)&~(sigbit(9)|sigbit(19));  // SIGKILL, SIGSTOP cannot be blocked
            if(a1==0)t_sigmask|=set;else if(a1==1)t_sigmask&=~set;else if(a1==2)t_sigmask=set;else return -kEINVAL;
        }
        if(a3)*ptr<uint64_t>(a3)=old;
        return 0;
    }
    case 127:if(a2!=8)return -kEINVAL;take_sent();if(a1)*ptr<uint64_t>(a1)=t_pending;return 0;  // rt_sigpending: this thread's (nothing is pending process-wide)
    case 131: {  // sigaltstack
        const uint64_t rsp=user_rsp_of(f);
        if(a2)*ptr<LinuxStackT>(a2)=altstack_state(rsp);
        if(a1) {
            if(on_altstack(rsp))return -kEPERM;
            const auto* st=ptr<const LinuxStackT>(a1);if(st->flags&~kSS_DISABLE)return -kEINVAL;
            if(!(st->flags&kSS_DISABLE) && st->size<2048)return -kENOMEM;
            t_altstack=*st;if(st->flags&kSS_DISABLE)t_altstack={0,kSS_DISABLE,0,0};
        }
        return 0;
    }
    case 62:  // kill: this process only; a handled signal goes to the calling thread
        if(a1!=0 && a1!=-1 && a1!=static_cast<int64_t>(GetCurrentProcessId()))return -kESRCH;
        return send_self(nr,a2,0);  // SI_USER
    case 234:case 297: {  // tgkill, rt_tgsigqueueinfo
        if(a1!=static_cast<int64_t>(GetCurrentProcessId()))return -kESRCH;
        if(a2==static_cast<int64_t>(GetCurrentThreadId()))return send_self(nr,a3,nr==234?-6:(a4?ptr<const LinuxSiginfo>(a4)->code:-1));  // SI_TKILL / the caller's code
        goto other_thread;
    }
    case 200:  // tkill
        if(a1==static_cast<int64_t>(GetCurrentThreadId()))return send_self(nr,a2,-6);
        {other_thread:
         const int64_t sig=nr==200?a2:a3;
         if(sig==0)return 0;
         if(sig<1 || sig>64)return -kEINVAL;
         if(send_to_waiter(static_cast<int>(nr==200?a1:a2),sig,nr==297?(a4?ptr<const LinuxSiginfo>(a4)->code:-1):-6))return 0;
         const KernelSigaction a=action_of(sig);
         if(a.handler==1 || (a.handler==0 && default_ignored(sig)))return 0;
         if(a.handler==0)default_fatal(sig,"sent to another thread by app native code");
         if(send_to_thread(static_cast<DWORD>(nr==200?a1:a2),sig,nr==297?(a4?ptr<const LinuxSiginfo>(a4)->code:-1):-6))return 0;
         char what[80];std::snprintf(what,sizeof what,"signal=%lld (%s) to a thread that never called the kernel",static_cast<long long>(sig),signal_name(sig));
         return unimplemented(nr,what);}
    case 130:  // rt_sigsuspend: ends with a handler's return, always -EINTR
        if(a2!=8)return -kEINVAL;
        if(!a1)return -kEFAULT;
        replace_mask(*ptr<const uint64_t>(a1));
        for(;;)wait_change(ready_generation(),-1);
    case 128:  // rt_sigtimedwait
        if(a4!=8)return -kEINVAL;
        if(!a1)return -kEFAULT;
        return do_sigtimedwait(*ptr<const uint64_t>(a1),ptr<LinuxSiginfo>(a2),ptr<const LinuxTimespec>(a3));
    case 222:return do_timer_create(a1,ptr<const LinuxSigevent>(a2),ptr<int32_t>(a3));
    case 223:case 224:case 225:case 226: {  // timer_settime, timer_gettime, timer_getoverrun, timer_delete
        const auto t=posix_timer(a1,nr==226);if(!t)return -kEINVAL;
        if(nr==225)return t->overrun;
        if(nr==226){notify_ready();return 0;}
        if(nr==224)return a2?timer_program(t->timer,0,nullptr,ptr<LinuxItimerspec>(a2)):-kEFAULT;
        return a3?timer_program(t->timer,a2,ptr<const LinuxItimerspec>(a3),ptr<LinuxItimerspec>(a4)):-kEINVAL;
    }
    case 15:sigreturn(f);
    default:return unimplemented(nr);
    }
}

// ------------------------------------------------------------------ the glue's host
struct Host {
    uint32_t version,size;
    void* (SYSV* map)(size_t);
    void (SYSV* set_thread_pointer)(void*);
    int (SYSV* gettid)();
    int (SYSV* getpid)();
    void (SYSV* log)(const char*);
    void (SYSV* fatal)(const char*);
    void* (SYSV* dlopen)(const char*,int,const void*);
    void* (SYSV* dlsym)(void*,const char*,const char*,const void*);
    int (SYSV* dlclose)(void*);
    char* (SYSV* dlerror)();
    int (SYSV* dladdr)(const void*,void*);
    int (SYSV* dl_iterate_phdr)(void*,void*);
    void* (SYSV* dlopen_ext)(const char*,int,const DlextInfo*,const void*);
    const char* progname;char** environment;const uint8_t* random16;uint32_t uid,gid;int target_sdk_version;
};
SYSV void* host_map(size_t size){return reserve_for_app(round_up(size,kPage),MEM_COMMIT,PAGE_READWRITE);}
SYSV void host_set_tp(void* tp) {
    set_thread_pointer(tp);
    if(adr_arm64::active())adr_arm64::state().tpidr=reinterpret_cast<uint64_t>(tp);
    else if(adr_arm32::active())adr_arm32::state().tpidruro=static_cast<uint32_t>(reinterpret_cast<uint64_t>(tp));
}
SYSV int host_gettid(){return static_cast<int>(GetCurrentThreadId());}
SYSV int host_getpid(){return static_cast<int>(GetCurrentProcessId());}
SYSV void host_log(const char* m){logf("ANDRODOS_BIONIC glue: %s",m);}
SYSV void host_fatal(const char* m){die("%s",m);}
uint8_t g_random16[16];
Host g_host{};
#include "bionic_arm64.inc"
#include "bionic_arm32.inc"
}  // namespace

// ------------------------------------------------------------------ interface
bool initialize(std::string& error) {
    if(g_initialized)return true;
    g_tp_slot=TlsAlloc();g_tls_slot=TlsAlloc();
    // The rewritten code reads TEB.TlsSlots[slot] directly: only the 64 inline slots qualify.
    if(g_tp_slot>=64 || g_tls_slot>=64){error="no inline TEB TLS slot is free for the bionic thread pointer";return false;}
    AddVectoredExceptionHandler(1,&vectored_handler);
    for(auto& b:g_random16){unsigned v=0;rand_s(&v);b=static_cast<uint8_t>(v);}
    g_actions[13].handler=1;  // SIGPIPE: ignored in an Android app process (inherited from the zygote)
    g_initialized=true;
    logf("ANDRODOS_BIONIC_RUNTIME tp_slot=%lu tls_slot=%lu fsgsbase=%d",g_tp_slot,g_tls_slot,IsProcessorFeaturePresent(PF_RDWRFSGSBASE_AVAILABLE)?1:0);
    return true;
}
uint32_t thread_pointer_teb_offset(){return teb_offset(g_tp_slot);}
uint32_t libc_tls_teb_offset(){return teb_offset(g_tls_slot);}
bool set_libc_tls(const void* image,size_t filesz,size_t memsz,std::string& error) {
    if(memsz>8 || filesz>memsz){error="libc.so's TLS block is larger than one TEB slot";return false;}
    g_tls_image=0;std::memcpy(&g_tls_image,image,filesz);g_has_tls=true;
    init_thread_tls_slot();return true;
}
bool start_glue(void* init,void* attach,const LoaderHooks& hooks,std::string& error) {
    g_hooks=hooks;
    g_host.version=2;g_host.size=sizeof(Host);
    g_host.map=&host_map;g_host.set_thread_pointer=&host_set_tp;g_host.gettid=&host_gettid;g_host.getpid=&host_getpid;
    g_host.log=&host_log;g_host.fatal=&host_fatal;
    g_host.dlopen=hooks.dlopen;g_host.dlsym=hooks.dlsym;g_host.dlclose=hooks.dlclose;g_host.dlerror=hooks.dlerror;
    g_host.dladdr=hooks.dladdr;g_host.dl_iterate_phdr=hooks.dl_iterate_phdr;g_host.dlopen_ext=hooks.dlopen_ext;
    g_host.progname="/system/bin/app_process64";
    // The app's environment (guest_environment.hpp), never the Windows process's.
    g_host.environment=AndroDosArtVmGuestEnviron();g_host.random16=g_random16;
    g_host.uid=kAppUid;g_host.gid=kAppUid;g_host.target_sdk_version=35;
    if(adr_arm32::active()) {
        adr_arm32::set_kernel({&arm32_system_call,&arm32_stopped,&arm32_fatal,&arm32_deliver_pending,&end_target});
        if(adr_arm32::call(static_cast<uint32_t>(reinterpret_cast<uint64_t>(init)),arm32_host())!=0){error="the 32-bit loader glue refused its host table";return false;}
        g_attach=reinterpret_cast<GlueAttach>(adr_arm32::host_pointer(static_cast<uint32_t>(reinterpret_cast<uint64_t>(attach)),"puu"));
        return true;
    }
    using Init=int (SYSV*)(const Host*);
    if(adr_arm64::active()) {
        // The table's functions are host code, which the guest may call as they are; its init and
        // attach functions are the guest's.
        adr_arm64::set_kernel({&arm64_system_call,&arm64_stopped,&arm64_fatal,&arm64_deliver_pending,&end_target});
        init=adr_arm64::host_pointer(reinterpret_cast<uint64_t>(init));attach=adr_arm64::host_pointer(reinterpret_cast<uint64_t>(attach));
        if(reinterpret_cast<Init>(init)(&g_host)!=0){error="the loader glue refused its host table";return false;}
    } else if(reinterpret_cast<Init>(init)(&g_host)!=0){error="the loader glue refused its host table";return false;}
    g_attach=reinterpret_cast<GlueAttach>(attach);
    return true;
}
bool glue_started(){return g_attach!=nullptr;}
void set_thread_end_glue(uint64_t end){g_end_attached.store(end,std::memory_order_release);}
void java_thread_ends() {
    const uint64_t end=g_end_attached.load(std::memory_order_acquire);
    void* const tp=thread_pointer();
    if(!end || !tp || t_record)return;  // t_record: made by libc, which ends it itself
    void* const block=adr_arm32::active()?low<void>(adr_arm32::call(static_cast<uint32_t>(end),tp)):adr_arm64::active()?reinterpret_cast<void*>(adr_arm64::call(end,tp)):reinterpret_cast<void* (SYSV*)(void*)>(end)(tp);
    host_set_tp(nullptr);
    if(block)VirtualFree(block,0,MEM_RELEASE);
}
// Code built for Linux never probes its stack page by page (no __chkstk): a frame larger than a
// page moves rsp past a Windows thread's guard page into reserved memory, where not even the
// exception dispatcher can run (the process ends). A thread that runs ELF code therefore gets its
// stack committed down to 64 KiB above its reserved bottom (kept reserved, with a guard page
// above it, so an overflow still faults), as a Linux thread's stack mapping is all usable. Its stack is
// what it was made with (thread_stack.h), not the reservation.
void commit_thread_stack() {
    auto* tib=reinterpret_cast<NT_TIB*>(NtCurrentTeb());
    const auto [low,high]=androdos_stack::current();
    const uintptr_t limit=reinterpret_cast<uintptr_t>(tib->StackLimit),bottom=low+16*kPage;
    if(limit<=bottom+kPage || limit>high)return;
    each_run(bottom,limit,[](uintptr_t at,size_t n,const MEMORY_BASIC_INFORMATION& mbi){
        if(mbi.State==MEM_RESERVE)VirtualAlloc(reinterpret_cast<void*>(at),n,MEM_COMMIT,PAGE_READWRITE);
        else if(mbi.State==MEM_COMMIT && (mbi.Protect&PAGE_GUARD)){DWORD old=0;VirtualProtect(reinterpret_cast<void*>(at),n,mbi.Protect&~PAGE_GUARD,&old);}
        return true;});
    VirtualAlloc(reinterpret_cast<void*>(bottom-kPage),kPage,MEM_COMMIT,PAGE_READWRITE|PAGE_GUARD);
    tib->StackLimit=reinterpret_cast<void*>(bottom);
}
void ensure_thread() {
    if(!g_attach || thread_pointer())return;
    if(adr_arm64::active() || adr_arm32::active()) {
        uintptr_t low=0,high=0;if(adr_arm64::active())adr_arm64::thread_stack(low,high);else adr_arm32::thread_stack(low,high);
        // Attaching runs guest code, which comes back here through its entry.
        set_thread_pointer(&g_host);
        g_attach(low,high);  // ends in host_set_tp
        self_target();
        return;
    }
    commit_thread_stack();
    const auto [low,high]=androdos_stack::current();
    g_attach(low,high);
    init_thread_tls_slot();
    self_target();  // a thread that only computes makes no system call, and pthread_kill reaches it all the same
}
void* syscall_entry(){return reinterpret_cast<void*>(&adr_bionic_syscall_entry);}
void register_code(uintptr_t start,uintptr_t end) {
    std::lock_guard<std::mutex> guard(g_code_lock);const size_t n=g_code_count.load();
    if(n>=kMaxCode)return;
    g_code_start[n].store(start,std::memory_order_relaxed);g_code_end[n].store(end,std::memory_order_relaxed);g_code_count.store(n+1,std::memory_order_release);
}
void set_code_hooks(const CodeHooks& hooks){g_code_hooks=hooks;}
void set_thread_end(void (*end)()){g_thread_end.store(end,std::memory_order_release);}
void register_library(uintptr_t start,uintptr_t end) {
    std::lock_guard<std::recursive_mutex> guard(g_own_lock);g_libraries[start]=end;
}
void register_code_image(uintptr_t start,uintptr_t end,void* library) {
    std::lock_guard<std::recursive_mutex> guard(g_own_lock);
    if(g_code_hooks.claim)g_images.push_back({start,end,library});
}
uint64_t fs_restores(){return g_restores;}
int dns_open_proxy(){const int64_t fd=open_dns_proxy();return fd<0?-1:static_cast<int>(fd);}
int64_t memory_create(uint64_t size){return memory_file(INVALID_HANDLE_VALUE,size,7,true);}
int64_t memory_adopt(HANDLE handle,int allowed){return memory_file(handle,0,allowed,true);}
int64_t memory_size(int fd) {
    const Slot s=slot_of(fd);if(!valid(s))return -kEBADF;
    LARGE_INTEGER size{};if(!s.file || s.file->memory<0)return -kENOTTY;
    return GetFileSizeEx(s.file->handle,&size)?size.QuadPart:-linux_error(GetLastError());
}
void java_file_closed(int fd) {
    std::shared_ptr<File> held;
    {std::lock_guard<std::mutex> guard(g_java_files_lock);auto it=g_java_files.find(fd);if(it==g_java_files.end())return;held=std::move(it->second);g_java_files.erase(it);}
    release_posix_locks(*held);
}
HANDLE file_handle(int fd) {
    const Slot s=slot_of(fd);HANDLE copy=nullptr;
    if(!s.file || s.file->kind!=Kind::file || s.file->directory || s.file->pipe || s.file->handle==INVALID_HANDLE_VALUE)return nullptr;
    return DuplicateHandle(GetCurrentProcess(),s.file->handle,GetCurrentProcess(),&copy,0,FALSE,DUPLICATE_SAME_ACCESS)?copy:nullptr;
}
int memory_protect(int fd,int prot) {
    const Slot s=slot_of(fd);if(!valid(s))return -kEBADF;
    if(!s.file || s.file->memory<0)return -kENOTTY;
    if(prot&~s.file->memory)return -kEINVAL;  // protections are only taken away
    s.file->memory=prot;return 0;
}
int64_t open_answer(std::shared_ptr<void>& end) {
    auto f=new_unix_end(kSOCK_STREAM,0);f->channel=new_channel(kSOCK_STREAM);f->side=0;end=f->channel;
    return install(std::move(f),true,0);
}
void answer(const std::shared_ptr<void>& end,const std::string& bytes) {
    Channel& c=*static_cast<Channel*>(end.get());
    {std::lock_guard<std::mutex> guard(c.lock);if(!c.closed[0]){c.queue[0].push_back(bytes);c.bytes[0]+=bytes.size();}c.closed[1]=true;++c.arrivals[0];}
    notify_ready();
}
void fatal(const char* message){die("%s",message);}
void log_line(const char* format,...) {
    va_list ap;va_start(ap,format);va_list copy;va_copy(copy,ap);
    const int n=std::vsnprintf(nullptr,0,format,copy);va_end(copy);
    std::string line(n>0?static_cast<size_t>(n):0,'\0');
    if(n>0)std::vsnprintf(line.data(),line.size()+1,format,ap);
    va_end(ap);write_line(line.c_str());
}

// A Linux system call made by the engine itself (the native Looper of app_native.cpp): the same
// dispatcher, without signal delivery.
int64_t host_syscall(int64_t nr,int64_t a1,int64_t a2,int64_t a3,int64_t a4,int64_t a5,int64_t a6) {
    SyscallFrame f{};f.nr=nr;f.rdi=static_cast<uint64_t>(a1);f.rsi=static_cast<uint64_t>(a2);f.rdx=a3;f.r10=a4;f.r8=a5;f.r9=a6;
    try{return dispatch(&f);}catch(...){return -kENOMEM;}
}
void watch_readiness(HANDLE event,bool add) {
    std::lock_guard<std::mutex> guard(g_watchers_lock);
    auto it=std::find(g_watchers.begin(),g_watchers.end(),event);
    if(add && it==g_watchers.end())g_watchers.push_back(event);
    if(!add && it!=g_watchers.end())g_watchers.erase(it);
}

// ------------------------------------------------------------------ Java's AF_UNIX sockets
// The same sockets for libcore's table (unix_sockets.h): a handle owns one File. Signals are the
// native code's (a broken pipe raises none here).
namespace {
using UnixHandle=std::shared_ptr<File>;
File& unix_file(void* handle){return **static_cast<UnixHandle*>(handle);}
template <class F> int64_t unix_call(F call) noexcept {try{return call();}catch(...){return -kENOMEM;}}
int unix_type(int type){return type==kSOCK_STREAM || type==kSOCK_DGRAM || type==kSOCK_SEQPACKET;}
const AdrUnixSockets g_unix_sockets={
    ADR_UNIX_SOCKETS_VERSION,
    [](int type) noexcept->void* {try{return unix_type(type)?new UnixHandle(new_unix_end(type,0)):nullptr;}catch(...){return nullptr;}},
    [](int type,void** out) noexcept->int64_t {return unix_call([&]()->int64_t {
        if(!unix_type(type))return -kESOCKTNOSUPPORT;
        auto c=new_channel(type);auto a=std::make_unique<UnixHandle>(new_unix_end(type,0)),b=std::make_unique<UnixHandle>(new_unix_end(type,0));
        (*a)->channel=c;(*b)->channel=c;(*b)->side=1;out[0]=a.release();out[1]=b.release();return 0;});},
    [](void* h) noexcept {
        File& f=unix_file(h);unix_shutdown(f,2);
        if(f.channel)channel_close(*f.channel,f.side);
        if(f.listener){std::lock_guard<std::mutex> guard(f.listener->lock);f.listener->closed=true;}
        notify_ready();},
    [](void* h) noexcept {delete static_cast<UnixHandle*>(h);},
    [](void* h,const void* address,uint32_t length) noexcept->int64_t {return unix_call([&]{return unix_bind(unix_file(h),address,length);});},
    [](void* h,const void* address,uint32_t length) noexcept->int64_t {return unix_call([&]{return unix_connect(unix_file(h),address,length);});},
    [](void* h,int backlog) noexcept->int64_t {return unix_call([&]{return unix_listen(unix_file(h),backlog);});},
    [](void* h,void** out) noexcept->int64_t {return unix_call([&]()->int64_t {
        int64_t error;auto next=unix_accept(unix_file(h),0,error);if(!next)return error;
        *out=new UnixHandle(std::move(next));return 0;});},
    [](void* h,const void* data,size_t n,int flags,const int* fds,int count,void (*close_fd)(int)) noexcept->int64_t {
        std::shared_ptr<Rights> rights;
        try {if(count>0){rights=std::make_shared<Rights>();rights->java.reserve(static_cast<size_t>(count));}}
        catch(...){for(int i=0;i<count;++i)close_fd(fds[i]);return -kENOMEM;}
        if(rights){rights->java.assign(fds,fds+count);rights->close_java=close_fd;}
        return unix_call([&]()->int64_t {
            if(count>static_cast<int>(kMaxRights))return -kEINVAL;
            const IoVecL v{const_cast<void*>(data),n};return unix_send(unix_file(h),&v,1,flags|kMSG_NOSIGNAL,46,std::move(rights));});},
    [](void* h,void* data,size_t n,int flags,int* fds,int room,int* count,int* out_flags) noexcept->int64_t {return unix_call([&]()->int64_t {
        std::shared_ptr<Rights> rights;int out=0;const IoVecL v{data,n};
        const int64_t r=unix_recv(unix_file(h),&v,1,flags,&out,&rights);
        int got=0;
        if(rights) {
            if(!rights->files.empty()){log_line("ANDRODOS_LOCAL_SOCKET descriptors sent by native code are closed");out|=kMSG_CTRUNC;}
            while(got<room && !rights->java.empty()){fds[got++]=rights->java.front();rights->java.erase(rights->java.begin());}
            if(!rights->java.empty())out|=kMSG_CTRUNC;
        }
        if(count)*count=got;
        if(out_flags)*out_flags=out;
        return r;});},
    [](void* h,int how) noexcept->int64_t {return unix_call([&]{return unix_shutdown(unix_file(h),how);});},
    [](void* h,int peer,void* address,uint32_t* length) noexcept->int64_t {return unix_call([&]()->int64_t {
        File& f=unix_file(h);if(peer && !f.channel)return -kENOTCONN;
        uint8_t buffer[110];const uint32_t n=unix_address(peer?f.peer_name:f.unix_name,buffer);
        std::memcpy(address,buffer,std::min(*length,n));*length=n;return 0;});},
    [](void* h,int level,int name,void* value,uint32_t* length) noexcept->int64_t {return unix_call([&]{return get_option(unix_file(h),level,name,value,length);});},
    [](void* h,int level,int name,const void* value,uint32_t length) noexcept->int64_t {return unix_call([&]{return set_option(unix_file(h),level,name,value,length);});},
    [](void* h,int on) noexcept {File& f=unix_file(h);f.status=on?(f.status|kO_NONBLOCK):(f.status&~kO_NONBLOCK);},
    [](void* h) noexcept->int64_t {
        File& f=unix_file(h);if(!f.channel)return unix_listening(f)?-kEINVAL:0;
        std::lock_guard<std::mutex> guard(f.channel->lock);const auto& queue=f.channel->queue[f.side];
        return static_cast<int64_t>(f.channel->datagram && !queue.empty()?queue.front().size():f.channel->bytes[f.side]);},
    [](void* h) noexcept->uint32_t {return file_bits(unix_file(h));}
};
}
const AdrUnixSockets* unix_sockets(){return &g_unix_sockets;}

}  // namespace adr_bionic

// libcore's socket table (owned_sockets.cpp, in libjavacore.so) finds this by name.
// For libjavacore.so (owned_files.cpp): Java closed this number.
extern "C" __attribute__((visibility("default"))) void AndroDosArtVmJavaFileClosed(int fd) {adr_bionic::java_file_closed(fd);}
extern "C" __attribute__((visibility("default"))) const AdrUnixSockets* AndroDosArtVmUnixSockets() noexcept {return adr_bionic::unix_sockets();}
extern "C" __attribute__((visibility("default"))) size_t AndroDosArtVmGuestWorkingDirectory(char* out,size_t size) {
    const std::string folder=adr_bionic::working_directory();
    if(out && size)std::snprintf(out,size,"%s",folder.c_str());
    return folder.size();
}

extern "C" int64_t adr_bionic_syscall(void* frame) noexcept {
    // ANDRODOS_BIONIC_TRACE=1 (tests, diagnostics): every call with its result.
    static const bool trace=[]{wchar_t v[4]{};return GetEnvironmentVariableW(L"ANDRODOS_BIONIC_TRACE",v,4)==1 && v[0]==L'1';}();
    auto* f=static_cast<adr_bionic::SyscallFrame*>(frame);
    int64_t result;
    adr_bionic::self_target();
    for(;;) {
        bool interrupted=false;
        try {adr_bionic::InterruptibleScope scope;result=adr_bionic::dispatch(f);}
        catch(const adr_bionic::Interrupted&) {result=-adr_bionic::kEINTR;interrupted=true;}
        catch(...) {result=-adr_bionic::kENOMEM;}
        const bool ready=adr_bionic::signal_waiting();
        const bool again=interrupted && (!ready || adr_bionic::starts_again(f->nr));
        if(ready)adr_bionic::deliver_pending(f,result);
        if(!again)break;
    }
    if(trace)std::fprintf(stderr,"ANDRODOS_BIONIC_TRACE tid=%lu %s(0x%llx, 0x%llx, 0x%llx, 0x%llx) = %lld\n",GetCurrentThreadId(),adr_bionic::syscall_name(f->nr),
        static_cast<unsigned long long>(f->rdi),static_cast<unsigned long long>(f->rsi),static_cast<unsigned long long>(f->rdx),static_cast<unsigned long long>(f->r10),
        static_cast<long long>(result));
    return result;
}
