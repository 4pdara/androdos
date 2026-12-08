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
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "bionic_runtime.hpp"
#include "guest_system_mount.hpp"

#define SYSV __attribute__((sysv_abi))

extern "C" int64_t adr_bionic_syscall(void* frame) noexcept;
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
    subq $104, %rsp
    andq $-16, %rsp
    movdqa %xmm0, 0(%rsp)
    movdqa %xmm1, 16(%rsp)
    movdqa %xmm2, 32(%rsp)
    movdqa %xmm3, 48(%rsp)
    movdqa %xmm4, 64(%rsp)
    movdqa %xmm5, 80(%rsp)
    cld
    leaq -64(%rbp), %rcx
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

namespace adr_bionic {
namespace {
// ------------------------------------------------------------------ logging
void write_line(const char* text) {
    std::fflush(stderr);
    std::string line(text);line+='\n';
    DWORD written=0;HANDLE err=GetStdHandle(STD_ERROR_HANDLE);
    if(err==nullptr || err==INVALID_HANDLE_VALUE || !WriteFile(err,line.data(),static_cast<DWORD>(line.size()),&written,nullptr))
        std::fputs(line.c_str(),stderr);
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
enum : int64_t {kEPERM=1,kENOENT=2,kESRCH=3,kEINTR=4,kEIO=5,kEBADF=9,kECHILD=10,kEAGAIN=11,kENOMEM=12,kEACCES=13,kEFAULT=14,kEBUSY=16,
    kEEXIST=17,kEXDEV=18,kENOTDIR=20,kEISDIR=21,kEINVAL=22,kEMFILE=24,kENOTTY=25,kENOSPC=28,kESPIPE=29,kEROFS=30,kEPIPE=32,kERANGE=34,
    kENAMETOOLONG=36,kENOSYS=38,kENOTEMPTY=39,kETIMEDOUT=110};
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
LoaderHooks g_hooks{};
std::atomic<uint64_t> g_restores{0};
// Executable ranges of rewritten ELF code, append-only and read without a lock (the safety net
// runs inside a vectored exception handler, for every access violation of the process).
constexpr size_t kMaxCode=1024;std::atomic<uintptr_t> g_code_start[kMaxCode],g_code_end[kMaxCode];std::atomic<size_t> g_code_count{0};
std::mutex g_code_lock;
constexpr uint32_t kAppUid=10000;  // AID_APP_START: the first application UID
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

// ------------------------------------------------------------------ clone children
struct ThreadRecord {
    void* windows_rsp=nullptr;ULONG_PTR stack_base=0,stack_limit=0;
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
struct Region {size_t size;bool view;HANDLE section;};
std::mutex g_memory_lock;std::map<uintptr_t,Region> g_regions;
DWORD protection(int prot) {
    const bool r=prot&kPROT_READ,w=prot&kPROT_WRITE,x=prot&kPROT_EXEC;
    if(x)return w?PAGE_EXECUTE_READWRITE:(r?PAGE_EXECUTE_READ:PAGE_EXECUTE);
    if(w)return PAGE_READWRITE;
    return r?PAGE_READONLY:PAGE_NOACCESS;
}
uint64_t round_up(uint64_t v,uint64_t a){return (v+a-1)&~(a-1);}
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
struct File {
    HANDLE handle=INVALID_HANDLE_VALUE;bool directory=false,pipe=false;int status=0;  // O_ACCMODE|O_APPEND|O_NONBLOCK
    std::string guest;std::mutex position;
    std::vector<std::pair<std::string,uint8_t>> listing;size_t next=0;bool listed=false;
    ~File(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
};
struct Slot {std::shared_ptr<File> file;bool cloexec=false;int standard=-1;};
std::mutex g_files_lock;std::vector<Slot> g_fds;
constexpr size_t kMaxFds=32768;
void init_fds(){if(g_fds.empty()){g_fds.resize(3);for(int i=0;i<3;++i)g_fds[i].standard=i;}}
Slot slot_of(int64_t fd) {
    std::lock_guard<std::mutex> guard(g_files_lock);init_fds();
    fd=static_cast<int32_t>(fd);  // a descriptor is an int to the kernel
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
// A guest path: absolute, relative to a directory descriptor, or relative to
// the working directory. A relative name with AT_FDCWD stays relative, exactly
// as libcore's files and the subset's open() treat it: the engine hands the
// app host-relative directories (ANDROID_DATA=../first, so getFilesDir() is
// "../first/app/files"), and native code must reach the same files as Java.
int64_t guest_name(int64_t dirfd,const char* path,std::string& guest) {
    if(!path)return -kEFAULT;
    if(!*path)return -kENOENT;
    // The kernel reads dirfd as an int: libc passes AT_FDCWD in a 32-bit
    // register, so the upper half of the 64-bit argument is zero.
    dirfd=static_cast<int32_t>(dirfd);
    if(path[0]=='/' || dirfd==kATFdcwd)guest=path;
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
    // No Windows namespace may be named from a guest path: drive letters and
    // streams (':') and UNC or device prefixes (two leading separators), as
    // libcore's adr_java::path refuses them.
    const auto separator=[](wchar_t c){return c==L'/' || c==L'\\';};
    if(out.find(L':')!=std::wstring::npos || (out.size()>1 && separator(out[0]) && separator(out[1])))return -kENOENT;
    // The same guest mounts as libcore's files and the subset's (/system, /data, /storage/emulated/0).
    if(adr_system_mount::translate(out)!=ERROR_SUCCESS)return -kENOENT;
    for(auto& c:out)if(c==L'/')c=L'\\';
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
LinuxTimespec cpu_time(bool thread) {
    FILETIME a,b,k,u;
    const BOOL ok=thread?GetThreadTimes(GetCurrentThread(),&a,&b,&k,&u):GetProcessTimes(GetCurrentProcess(),&a,&b,&k,&u);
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
    default:return -kEINVAL;
    }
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

// ------------------------------------------------------------------ futex
// FUTEX_WAIT/WAKE (with the private flag, bitset forms and absolute timeouts) over
// WaitOnAddress/WakeByAddress*. Waking returns 0 (Windows does not count woken waiters;
// bionic does not use the count).
int64_t futex(uint32_t* address,int64_t op,uint32_t value,const LinuxTimespec* timeout,uint32_t value3) {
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
        if(!WaitOnAddress(address,&expected,sizeof expected,ms))return GetLastError()==ERROR_TIMEOUT?-kETIMEDOUT:-kEINTR;
        return 0;
    }
    case 1:case 10:  // FUTEX_WAKE, FUTEX_WAKE_BITSET
        if(cmd==10 && value3==0)return -kEINVAL;
        if(value>=0x7fffffffu)WakeByAddressAll(address);
        else for(uint32_t i=0;i<value;++i)WakeByAddressSingle(address);
        return 0;
    default:{char what[32];std::snprintf(what,sizeof what,"op=%lld",cmd);return unimplemented(202,what);}
    }
}

// ------------------------------------------------------------------ clone
struct CloneStart {uint64_t child_rsp,resume;void* tls;int* child_tid;uint64_t flags;HANDLE ready;};
constexpr uint64_t kCLONE_VM=0x100,kCLONE_FS=0x200,kCLONE_FILES=0x400,kCLONE_SIGHAND=0x800,kCLONE_THREAD=0x10000,kCLONE_SETTLS=0x80000,
    kCLONE_PARENT_SETTID=0x100000,kCLONE_CHILD_CLEARTID=0x200000,kCLONE_CHILD_SETTID=0x1000000,kCLONE_VFORK=0x4000;
[[noreturn]] void finish_child(void* raw) {
    auto* record=static_cast<ThreadRecord*>(raw);
    // Back on this thread's own Windows stack: restore its bounds, then release the bionic
    // stack (if the thread asked to unmap it) and tell joiners (CLONE_CHILD_CLEARTID).
    auto* tib=reinterpret_cast<NT_TIB*>(NtCurrentTeb());
    tib->StackBase=reinterpret_cast<void*>(record->stack_base);tib->StackLimit=reinterpret_cast<void*>(record->stack_limit);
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
    if(start.flags&kCLONE_SETTLS)set_thread_pointer(start.tls);
    init_thread_tls_slot();
    const int tid=static_cast<int>(GetCurrentThreadId());
    if(start.flags&kCLONE_CHILD_SETTID)__atomic_store_n(start.child_tid,tid,__ATOMIC_SEQ_CST);
    if(start.flags&kCLONE_CHILD_CLEARTID)record->clear_tid=start.child_tid;
    // The child runs on the stack bionic allocated for it: tell Windows its bounds (the
    // reservation that holds it), as fibers do, so stack checks and exception dispatch accept it.
    {
        std::lock_guard<std::mutex> guard(g_memory_lock);
        auto it=region_of(start.child_rsp-1);
        if(it!=g_regions.end()){tib->StackLimit=reinterpret_cast<void*>(it->first);tib->StackBase=reinterpret_cast<void*>(it->first+it->second.size);}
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
const char* signal_name(int64_t s) {
    static const char* names[]={"0","SIGHUP","SIGINT","SIGQUIT","SIGILL","SIGTRAP","SIGABRT","SIGBUS","SIGFPE","SIGKILL","SIGUSR1","SIGSEGV",
        "SIGUSR2","SIGPIPE","SIGALRM","SIGTERM","SIGSTKFLT","SIGCHLD","SIGCONT","SIGSTOP","SIGTSTP","SIGTTIN","SIGTTOU","SIGURG","SIGXCPU",
        "SIGXFSZ","SIGVTALRM","SIGPROF","SIGWINCH","SIGIO","SIGPWR","SIGSYS"};
    return s>=0 && s<32?names[s]:"SIGRT";
}
// A signal sent to this process. With the default action of ending the process, it ends with
// 128+signal as Linux would (logged); ignored signals are dropped; delivery to an installed
// handler is not implemented (-ENOSYS, logged), so abort() falls back to its default action.
int64_t send_signal(int64_t nr,int64_t sig) {
    if(sig==0)return 0;
    if(sig<1 || sig>64)return -kEINVAL;
    KernelSigaction action;{std::lock_guard<std::mutex> guard(g_signal_lock);action=g_actions[sig];}
    const bool ignore_default=sig==17 || sig==18 || sig==23 || sig==28;  // SIGCHLD, SIGCONT, SIGURG, SIGWINCH
    if(action.handler==1 || (action.handler==0 && ignore_default))return 0;  // SIG_IGN / ignored by default
    if(action.handler==0) {
        logf("ANDRODOS_BIONIC_SIGNAL fatal signal %lld (%s) raised by app native code (%s): the process ends",sig,signal_name(sig),syscall_name(nr));
        TerminateProcess(GetCurrentProcess(),static_cast<UINT>(128+sig));for(;;)Sleep(INFINITE);
    }
    char what[64];std::snprintf(what,sizeof what,"signal=%lld (%s) to an installed handler",sig,signal_name(sig));return unimplemented(nr,what);
}

// ------------------------------------------------------------------ the dispatcher
struct SyscallFrame {int64_t nr;uint64_t resume;int64_t r9,r8,r10,rdx,rsi,rdi;uint64_t rbp,ret;};
template<class T> T* ptr(int64_t v){return reinterpret_cast<T*>(v);}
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
int64_t do_openat(int64_t dirfd,const char* path,int64_t flags,int64_t mode) {
    std::wstring host;std::string guest;if(int64_t r=resolve(dirfd,path,host,&guest))return r;
    const int access=flags&kO_ACCMODE;
    DWORD desired=access==kO_WRONLY?GENERIC_WRITE:access==kO_RDWR?GENERIC_READ|GENERIC_WRITE:GENERIC_READ;
    if(flags&kO_PATH)desired=FILE_READ_ATTRIBUTES;
    DWORD disposition=OPEN_EXISTING;
    if(flags&kO_CREAT)disposition=(flags&kO_EXCL)?CREATE_NEW:(flags&kO_TRUNC)?CREATE_ALWAYS:OPEN_ALWAYS;
    else if(flags&kO_TRUNC)disposition=TRUNCATE_EXISTING;
    if((flags&kO_TRUNC) && access==0)desired|=GENERIC_WRITE;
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
    if((flags&kO_CREAT) && !(mode&0222))SetFileAttributesW(host.c_str(),FILE_ATTRIBUTE_READONLY);
    auto file=std::make_shared<File>();file->handle=h;file->directory=dir;file->status=static_cast<int>(flags&(kO_ACCMODE|kO_APPEND|kO_NONBLOCK));
    file->guest=guest;while(file->guest.size()>1 && file->guest.back()=='/')file->guest.pop_back();
    return install(std::move(file),flags&kO_CLOEXEC);
}
int64_t do_stat_path(int64_t dirfd,const char* path,LinuxStat* out,int64_t flags) {
    if(!out)return -kEFAULT;
    if(path && !*path && (flags&0x1000)) {  // AT_EMPTY_PATH
        Slot s=slot_of(dirfd);if(!valid(s))return -kEBADF;
        if(s.standard>=0){fill_standard_stat(out);return 0;}
        BY_HANDLE_FILE_INFORMATION info;if(!GetFileInformationByHandle(s.file->handle,&info))return -linux_error(GetLastError());
        fill_stat(info,out);return 0;
    }
    std::wstring host;if(int64_t r=resolve(dirfd,path,host))return r;
    HANDLE h=open_host(host,FILE_READ_ATTRIBUTES,OPEN_EXISTING);
    if(h==INVALID_HANDLE_VALUE)return -linux_error(GetLastError());
    BY_HANDLE_FILE_INFORMATION info;const BOOL ok=GetFileInformationByHandle(h,&info);const DWORD e=GetLastError();CloseHandle(h);
    if(!ok)return -linux_error(e);
    fill_stat(info,out);return 0;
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
int64_t do_mmap(uintptr_t address,size_t length,int prot,int flags,int64_t fd,int64_t offset) {
    if(!length || (offset&(kPage-1)))return -kEINVAL;
    const size_t size=round_up(length,kPage);
    if(flags&kMAP_ANONYMOUS) {
        std::lock_guard<std::mutex> guard(g_memory_lock);
        if(flags&(kMAP_FIXED|kMAP_FIXED_NOREPLACE)) {
            if(address&(kPage-1))return -kEINVAL;
            auto it=region_of(address);
            if(it!=g_regions.end() && !it->second.view && address+size<=it->first+it->second.size) {
                if(flags&kMAP_FIXED_NOREPLACE)return -kEEXIST;
                if(!fresh_pages(address,size,prot))return -kENOMEM;
                return static_cast<int64_t>(address);
            }
            if(it!=g_regions.end() || ((flags&kMAP_FIXED) && region_of(address+size-1)!=g_regions.end()))
                return unsupported_option(9,"MAP_FIXED across mappings at",static_cast<int64_t>(address),-kEINVAL);
            void* p=VirtualAlloc(reinterpret_cast<void*>(address),size,MEM_RESERVE|(prot?MEM_COMMIT:0),protection(prot));
            if(!p || reinterpret_cast<uintptr_t>(p)!=address){if(p)VirtualFree(p,0,MEM_RELEASE);return -kENOMEM;}
            g_regions[address]={size,false,nullptr};return static_cast<int64_t>(address);
        }
        // Top down, as Linux places mmap regions: the low 4 GiB stay for ART's 32-bit references.
        void* p=VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_TOP_DOWN|(prot?MEM_COMMIT:0),protection(prot));
        if(!p)return -kENOMEM;
        g_regions[reinterpret_cast<uintptr_t>(p)]={size,false,nullptr};return reinterpret_cast<int64_t>(p);
    }
    if(flags&(kMAP_FIXED|kMAP_FIXED_NOREPLACE))return unsupported_option(9,"MAP_FIXED file mapping at",static_cast<int64_t>(address),-kEINVAL);
    Slot s=slot_of(fd);if(!s.file || s.file->directory)return -kEBADF;
    const bool write=prot&kPROT_WRITE,shared=flags&kMAP_SHARED;
    if(write && shared && (s.file->status&kO_ACCMODE)==0)return -kEACCES;
    HANDLE section=CreateFileMappingW(s.file->handle,nullptr,write&&shared?PAGE_READWRITE:(prot&kPROT_EXEC?PAGE_EXECUTE_READ:PAGE_READONLY),0,0,nullptr);
    if(!section)return -linux_error(GetLastError());
    DWORD access=write?(shared?FILE_MAP_WRITE:FILE_MAP_COPY):FILE_MAP_READ;
    if(prot&kPROT_EXEC)access|=FILE_MAP_EXECUTE;
    void* p=MapViewOfFile(section,access,static_cast<DWORD>(static_cast<uint64_t>(offset)>>32),static_cast<DWORD>(offset),length);
    if(!p){const DWORD e=GetLastError();CloseHandle(section);return -linux_error(e);}
    std::lock_guard<std::mutex> guard(g_memory_lock);g_regions[reinterpret_cast<uintptr_t>(p)]={size,true,section};
    return reinterpret_cast<int64_t>(p);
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
            UnmapViewOfFile(reinterpret_cast<void*>(base));CloseHandle(region.section);it=g_regions.erase(it);continue;
        }
        if(from==base && to==base+region.size){VirtualFree(reinterpret_cast<void*>(base),0,MEM_RELEASE);it=g_regions.erase(it);continue;}
        each_run(from,to,[](uintptr_t at,size_t n,const MEMORY_BASIC_INFORMATION& mbi){
            if(mbi.State==MEM_COMMIT)VirtualFree(reinterpret_cast<void*>(at),n,MEM_DECOMMIT);return true;});
        it=g_regions.upper_bound(base);
    }
    return 0;  // Linux: unmapping pages that are not mapped succeeds
}
int64_t do_mprotect(uintptr_t address,size_t length,int prot) {
    if(address&(kPage-1))return -kEINVAL;
    const uintptr_t end=address+round_up(length,kPage);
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
    case 4:if(s.file)s.file->status=(s.file->status&kO_ACCMODE)|static_cast<int>(arg&(kO_APPEND|kO_NONBLOCK));return 0;  // F_SETFL
    default:{char what[32];std::snprintf(what,sizeof what,"cmd=%lld",cmd);return unimplemented(72,what);}
    }
}
struct LinuxUtsname {char sysname[65],nodename[65],release[65],version[65],machine[65],domainname[65];};
struct LinuxSysinfo {int64_t uptime;uint64_t loads[3],totalram,freeram,sharedram,bufferram,totalswap,freeswap;uint16_t procs,pad;uint64_t totalhigh,freehigh;uint32_t mem_unit;char f[4];};
struct LinuxRlimit {uint64_t cur,max;};
struct LinuxTimeval {int64_t sec,usec;};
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
    const uint64_t user_rsp=reinterpret_cast<uint64_t>(&f->ret)+8+128;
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
        std::shared_ptr<File> held;
        {std::lock_guard<std::mutex> guard(g_files_lock);init_fds();
         if(a1<0 || static_cast<size_t>(a1)>=g_fds.size() || !valid(g_fds[a1]))return -kEBADF;
         held=std::move(g_fds[a1].file);g_fds[a1]=Slot{};}
        return 0;
    }
    case 8: {  // lseek
        Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
        if(s.standard>=0 || s.file->pipe)return -kESPIPE;
        const DWORD method=a3==0?FILE_BEGIN:a3==1?FILE_CURRENT:a3==2?FILE_END:0xffffffff;
        if(method==0xffffffff)return -kEINVAL;
        if(s.file->directory){if(a2==0 && a3==0){std::lock_guard<std::mutex> g(s.file->position);s.file->next=0;s.file->listed=false;s.file->listing.clear();return 0;}return -kEINVAL;}
        std::lock_guard<std::mutex> guard(s.file->position);
        LARGE_INTEGER move;move.QuadPart=a2;LARGE_INTEGER at{};
        if(!SetFilePointerEx(s.file->handle,move,&at,method))return -linux_error(GetLastError());
        return static_cast<int64_t>(at.QuadPart);
    }
    case 5:return do_stat_path(a1,"",ptr<LinuxStat>(a2),0x1000);  // fstat
    case 262:return do_stat_path(a1,ptr<const char>(a2),ptr<LinuxStat>(a3),a4);  // newfstatat
    case 257:return do_openat(a1,ptr<const char>(a2),a3,a4);
    case 217:return do_getdents(a1,ptr<uint8_t>(a2),static_cast<size_t>(a3));
    case 72:return do_fcntl(a1,a2,a3);
    case 32:{Slot s=slot_of(a1);if(!valid(s))return -kEBADF;std::lock_guard<std::mutex> guard(g_files_lock);
        for(size_t i=0;i<kMaxFds;++i){if(i>=g_fds.size())g_fds.resize(i+1);if(!valid(g_fds[i])){g_fds[i]=s;g_fds[i].cloexec=false;return static_cast<int64_t>(i);}}
        return -kEMFILE;}
    case 292: {  // dup3
        if(a1==a2)return -kEINVAL;
        Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
        if(a2<0 || static_cast<size_t>(a2)>=kMaxFds)return -kEBADF;
        std::lock_guard<std::mutex> guard(g_files_lock);if(static_cast<size_t>(a2)>=g_fds.size())g_fds.resize(a2+1);
        g_fds[a2]=s;g_fds[a2].cloexec=a3&kO_CLOEXEC;return a2;
    }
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
        return MoveFileExW(from.c_str(),to.c_str(),(a5&1)?0:MOVEFILE_REPLACE_EXISTING)?0:-linux_error(GetLastError());
    }
    case 269:case 439: {  // faccessat, faccessat2
        std::wstring host;if(int64_t r=resolve(a1,ptr<const char>(a2),host))return r;
        const DWORD attributes=GetFileAttributesW(host.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES)return -linux_error(GetLastError());
        if((a3&2) && (attributes&FILE_ATTRIBUTE_READONLY))return -kEACCES;
        return 0;
    }
    case 267: {  // readlinkat: no symbolic links in the guest file system
        std::wstring host;if(int64_t r=resolve(a1,ptr<const char>(a2),host))return r;
        return GetFileAttributesW(host.c_str())==INVALID_FILE_ATTRIBUTES?-linux_error(GetLastError()):-kEINVAL;
    }
    case 77: {  // ftruncate
        Slot s=slot_of(a1);if(!s.file || s.file->directory)return -kEBADF;
        if(a2<0)return -kEINVAL;
        std::lock_guard<std::mutex> guard(s.file->position);
        FILE_END_OF_FILE_INFO eof;eof.EndOfFile.QuadPart=a2;
        return SetFileInformationByHandle(s.file->handle,FileEndOfFileInfo,&eof,sizeof eof)?0:-linux_error(GetLastError());
    }
    case 76: {  // truncate
        std::wstring host;if(int64_t r=resolve(kATFdcwd,ptr<const char>(a1),host))return r;
        if(a2<0)return -kEINVAL;
        HANDLE h=open_host(host,GENERIC_WRITE,OPEN_EXISTING);if(h==INVALID_HANDLE_VALUE)return -linux_error(GetLastError());
        FILE_END_OF_FILE_INFO eof;eof.EndOfFile.QuadPart=a2;const BOOL ok=SetFileInformationByHandle(h,FileEndOfFileInfo,&eof,sizeof eof);const DWORD e=GetLastError();CloseHandle(h);
        return ok?0:-linux_error(e);
    }
    case 74:case 75:{Slot s=slot_of(a1);if(!valid(s))return -kEBADF;if(s.standard>=0)return -kEINVAL;
        return FlushFileBuffers(s.file->handle)||s.file->directory?0:-linux_error(GetLastError());}
    case 16: {  // ioctl
        Slot s=slot_of(a1);if(!valid(s))return -kEBADF;
        if(a2==0x5421){if(s.file){int v=0;std::memcpy(&v,ptr<int>(a3),4);s.file->status=v?(s.file->status|kO_NONBLOCK):(s.file->status&~kO_NONBLOCK);}return 0;}  // FIONBIO
        if(a2==0x5401)return -kENOTTY;  // TCGETS: nothing here is a terminal
        return unsupported_option(16,"request",a2,-kENOTTY);
    }
    case 79: {  // getcwd: the working directory of an app process is "/"
        if(!a1)return -kEFAULT;
        if(a2<2)return -kERANGE;
        std::memcpy(ptr<char>(a1),"/",2);return 2;
    }
    case 95:return g_umask.exchange(static_cast<uint32_t>(a1&0777));
    case 293: {  // pipe2
        HANDLE r=nullptr,w=nullptr;if(!CreatePipe(&r,&w,nullptr,0))return -linux_error(GetLastError());
        auto fr=std::make_shared<File>();fr->handle=r;fr->pipe=true;fr->status=0|static_cast<int>(a2&kO_NONBLOCK);
        auto fw=std::make_shared<File>();fw->handle=w;fw->pipe=true;fw->status=kO_WRONLY|static_cast<int>(a2&kO_NONBLOCK);
        const int64_t x=install(fr,a2&kO_CLOEXEC);if(x<0)return x;
        const int64_t y=install(fw,a2&kO_CLOEXEC);if(y<0){std::lock_guard<std::mutex> g(g_files_lock);g_fds[x]=Slot{};return y;}
        int* out=ptr<int>(a1);out[0]=static_cast<int>(x);out[1]=static_cast<int>(y);return 0;
    }
    // ---- memory
    case 9:return do_mmap(static_cast<uintptr_t>(a1),static_cast<size_t>(a2),static_cast<int>(a3),static_cast<int>(a4),a5,a6);
    case 11:return do_munmap(static_cast<uintptr_t>(a1),static_cast<size_t>(a2),user_rsp);
    case 10:return do_mprotect(static_cast<uintptr_t>(a1),static_cast<size_t>(a2),static_cast<int>(a3));
    case 28:return do_madvise(static_cast<uintptr_t>(a1),static_cast<size_t>(a2),a3);
    case 26:return 0;  // msync: file views are written back by the system cache
    // ---- threads, futex, scheduling
    case 202:return futex(ptr<uint32_t>(a1),a2,static_cast<uint32_t>(a3),ptr<const LinuxTimespec>(a4),static_cast<uint32_t>(a6));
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
        if(t_record){t_record->exit_status=static_cast<int>(a1);adr_bionic_switch_stack(t_record->windows_rsp,&finish_child,t_record);}
        logf("ANDRODOS_BIONIC exit(%lld) on a thread AndroDos did not create through clone: the thread ends",a1);
        set_thread_pointer(nullptr);ExitThread(static_cast<DWORD>(a1));
    }
    case 231:  // exit_group: the process ends
        logf("ANDRODOS_BIONIC exit_group(%lld): the app process ends",a1);
        TerminateProcess(GetCurrentProcess(),static_cast<UINT>(a1&0xff));for(;;)Sleep(INFINITE);
    case 61:case 247:return -kECHILD;  // wait4, waitid: an app process has no children here
    // ---- time
    case 228:{LinuxTimespec t;if(int64_t r=clock_now(a1,t))return r;if(!a2)return -kEFAULT;*ptr<LinuxTimespec>(a2)=t;return 0;}
    case 229: {  // clock_getres
        LinuxTimespec t;if(int64_t r=clock_now(a1,t))return r;
        if(a2)*ptr<LinuxTimespec>(a2)={0,a1==5||a1==6?4000000:1};return 0;
    }
    case 96:{if(a1){LinuxTimespec t=realtime();*ptr<LinuxTimeval>(a1)={t.sec,t.nsec/1000};}if(a2)std::memset(ptr<void>(a2),0,8);return 0;}
    case 35: {  // nanosleep
        const auto* req=ptr<const LinuxTimespec>(a1);if(!req)return -kEFAULT;
        if(req->nsec<0 || req->nsec>=1000000000 || req->sec<0)return -kEINVAL;
        sleep_ns(to_ns(*req));if(a2)*ptr<LinuxTimespec>(a2)={0,0};return 0;
    }
    case 230: {  // clock_nanosleep
        const auto* req=ptr<const LinuxTimespec>(a3);if(!req)return -kEFAULT;
        if(req->nsec<0 || req->nsec>=1000000000)return -kEINVAL;
        LinuxTimespec now;if(int64_t r=clock_now(a1,now))return r;
        int64_t ns=to_ns(*req);if(a2&1)ns-=to_ns(now);  // TIMER_ABSTIME
        sleep_ns(ns);if(a4 && !(a2&1))*ptr<LinuxTimespec>(a4)={0,0};return 0;
    }
    case 98: {  // getrusage
        if(!a2)return -kEFAULT;
        LinuxRusage* u=ptr<LinuxRusage>(a2);std::memset(u,0,sizeof *u);
        FILETIME c,e,k,us;const BOOL ok=a1==1?GetThreadTimes(GetCurrentThread(),&c,&e,&k,&us):GetProcessTimes(GetCurrentProcess(),&c,&e,&k,&us);
        if(ok){auto tv=[](const FILETIME& t){const uint64_t v=(static_cast<uint64_t>(t.dwHighDateTime)<<32)|t.dwLowDateTime;return LinuxTimeval{static_cast<int64_t>(v/10000000),static_cast<int64_t>((v%10000000)/10)};};
            u->utime=tv(us);u->stime=tv(k);}
        return 0;
    }
    case 271: {  // ppoll: as a sleep when no descriptor is given
        if(a2!=0)return unimplemented(271,"with descriptors");
        const auto* t=ptr<const LinuxTimespec>(a3);
        if(!t)return unimplemented(271,"without descriptors and without a timeout");
        sleep_ns(to_ns(*t));return 0;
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
        if(!a1)return -kEFAULT;
        auto* u=ptr<LinuxUtsname>(a1);std::memset(u,0,sizeof *u);
        std::strcpy(u->sysname,"Linux");std::strcpy(u->nodename,"localhost");std::strcpy(u->release,"6.6.0-androdos");
        std::strcpy(u->version,"#1 SMP PREEMPT");std::strcpy(u->machine,"x86_64");std::strcpy(u->domainname,"(none)");return 0;
    }
    case 99: {  // sysinfo
        if(!a1)return -kEFAULT;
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
        std::lock_guard<std::mutex> guard(g_signal_lock);
        if(a3)*ptr<KernelSigaction>(a3)=g_actions[a1];
        if(a2)g_actions[a1]=*ptr<const KernelSigaction>(a2);
        return 0;
    }
    case 14: {  // rt_sigprocmask
        if(a4!=8)return -kEINVAL;
        const uint64_t old=t_sigmask;
        if(a2) {
            const uint64_t set=*ptr<const uint64_t>(a2)&~((1ull<<8)|(1ull<<18));  // SIGKILL, SIGSTOP cannot be blocked
            if(a1==0)t_sigmask|=set;else if(a1==1)t_sigmask&=~set;else if(a1==2)t_sigmask=set;else return -kEINVAL;
        }
        if(a3)*ptr<uint64_t>(a3)=old;
        return 0;
    }
    case 127:if(a1)*ptr<uint64_t>(a1)=0;return 0;  // rt_sigpending: nothing is ever pending
    case 131: {  // sigaltstack
        if(a2)*ptr<LinuxStackT>(a2)=t_altstack;
        if(a1){const auto* s=ptr<const LinuxStackT>(a1);if(s->flags&~2)return -kEINVAL;if(!(s->flags&2) && s->size<2048)return -kENOMEM;t_altstack=*s;}
        return 0;
    }
    case 62:  // kill
        if(a1!=0 && a1!=static_cast<int64_t>(GetCurrentProcessId()))return -kESRCH;
        return send_signal(nr,a2);
    case 234:case 297:  // tgkill, rt_tgsigqueueinfo
        if(a1!=static_cast<int64_t>(GetCurrentProcessId()))return -kESRCH;
        return send_signal(nr,a3);
    case 200:return send_signal(nr,a2);  // tkill
    case 15:return unimplemented(15,"(signal frames are never delivered)");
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
    const char* progname;char** environment;const uint8_t* random16;uint32_t uid,gid;int target_sdk_version;
};
SYSV void* host_map(size_t size){return VirtualAlloc(nullptr,round_up(size,kPage),MEM_RESERVE|MEM_COMMIT|MEM_TOP_DOWN,PAGE_READWRITE);}
SYSV void host_set_tp(void* tp){set_thread_pointer(tp);}
SYSV int host_gettid(){return static_cast<int>(GetCurrentThreadId());}
SYSV int host_getpid(){return static_cast<int>(GetCurrentProcessId());}
SYSV void host_log(const char* m){logf("ANDRODOS_BIONIC glue: %s",m);}
SYSV void host_fatal(const char* m){die("%s",m);}
uint8_t g_random16[16];
char g_env0[]="ANDROID_DATA=/data",g_env1[]="ANDROID_ROOT=/system",g_env2[]="PATH=/product/bin:/apex/com.android.runtime/bin:/system/bin:/system/xbin";
char* g_environ[]={g_env0,g_env1,g_env2,nullptr};
Host g_host{};
}  // namespace

// ------------------------------------------------------------------ interface
bool initialize(std::string& error) {
    if(g_initialized)return true;
    g_tp_slot=TlsAlloc();g_tls_slot=TlsAlloc();
    // The rewritten code reads TEB.TlsSlots[slot] directly: only the 64 inline slots qualify.
    if(g_tp_slot>=64 || g_tls_slot>=64){error="no inline TEB TLS slot is free for the bionic thread pointer";return false;}
    AddVectoredExceptionHandler(1,&fs_safety_net);
    for(auto& b:g_random16){unsigned v=0;rand_s(&v);b=static_cast<uint8_t>(v);}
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
    g_host.version=1;g_host.size=sizeof(Host);
    g_host.map=&host_map;g_host.set_thread_pointer=&host_set_tp;g_host.gettid=&host_gettid;g_host.getpid=&host_getpid;
    g_host.log=&host_log;g_host.fatal=&host_fatal;
    g_host.dlopen=hooks.dlopen;g_host.dlsym=hooks.dlsym;g_host.dlclose=hooks.dlclose;g_host.dlerror=hooks.dlerror;
    g_host.dladdr=hooks.dladdr;g_host.dl_iterate_phdr=hooks.dl_iterate_phdr;
    g_host.progname="/system/bin/app_process64";g_host.environment=g_environ;g_host.random16=g_random16;
    g_host.uid=kAppUid;g_host.gid=kAppUid;g_host.target_sdk_version=35;
    using Init=int (SYSV*)(const Host*);
    if(reinterpret_cast<Init>(init)(&g_host)!=0){error="the loader glue refused its host table";return false;}
    g_attach=reinterpret_cast<GlueAttach>(attach);
    return true;
}
bool glue_started(){return g_attach!=nullptr;}
// Code built for Linux never probes its stack page by page (no __chkstk): a frame larger than a
// page moves rsp past a Windows thread's guard page into reserved memory, where not even the
// exception dispatcher can run (the process ends). A thread that runs ELF code therefore gets its
// stack committed down to 64 KiB above its reserved bottom (kept reserved, with a guard page
// above it, so an overflow still faults), as a Linux thread's stack mapping is all usable.
void commit_thread_stack() {
    auto* tib=reinterpret_cast<NT_TIB*>(NtCurrentTeb());
    ULONG_PTR low=0,high=0;GetCurrentThreadStackLimits(&low,&high);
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
    commit_thread_stack();
    ULONG_PTR low=0,high=0;GetCurrentThreadStackLimits(&low,&high);
    g_attach(low,high);
    init_thread_tls_slot();
}
void* syscall_entry(){return reinterpret_cast<void*>(&adr_bionic_syscall_entry);}
void register_code(uintptr_t start,uintptr_t end) {
    std::lock_guard<std::mutex> guard(g_code_lock);const size_t n=g_code_count.load();
    if(n>=kMaxCode)return;
    g_code_start[n].store(start,std::memory_order_relaxed);g_code_end[n].store(end,std::memory_order_relaxed);g_code_count.store(n+1,std::memory_order_release);
}
uint64_t fs_restores(){return g_restores;}
void log_line(const char* format,...) {
    va_list ap;va_start(ap,format);va_list copy;va_copy(copy,ap);
    const int n=std::vsnprintf(nullptr,0,format,copy);va_end(copy);
    std::string line(n>0?static_cast<size_t>(n):0,'\0');
    if(n>0)std::vsnprintf(line.data(),line.size()+1,format,ap);
    va_end(ap);write_line(line.c_str());
}

}  // namespace adr_bionic

extern "C" int64_t adr_bionic_syscall(void* frame) noexcept {
    // ANDRODOS_BIONIC_TRACE=1 (tests, diagnostics): every call with its result.
    static const bool trace=[]{wchar_t v[4]{};return GetEnvironmentVariableW(L"ANDRODOS_BIONIC_TRACE",v,4)==1 && v[0]==L'1';}();
    auto* f=static_cast<adr_bionic::SyscallFrame*>(frame);
    int64_t result;
    try {result=adr_bionic::dispatch(f);}
    catch(...) {result=-adr_bionic::kENOMEM;}
    if(trace)std::fprintf(stderr,"ANDRODOS_BIONIC_TRACE tid=%lu %s(0x%llx, 0x%llx, 0x%llx, 0x%llx) = %lld\n",GetCurrentThreadId(),adr_bionic::syscall_name(f->nr),
        static_cast<unsigned long long>(f->rdi),static_cast<unsigned long long>(f->rsi),static_cast<unsigned long long>(f->rdx),static_cast<unsigned long long>(f->r10),
        static_cast<long long>(result));
    return result;
}
