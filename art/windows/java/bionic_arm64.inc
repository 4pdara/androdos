// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The Linux kernel's side of arm64-v8a app code (docs/ARM-TRANSLATION.md): part of
// bionic_runtime.cpp, inside its unnamed namespace. A system call of the guest arrives with the
// arm64 (generic) number and layouts and goes to the same dispatcher as an x86-64 one; threads,
// signal frames and the end of a thread are the guest's own.

// arm64 number -> x86_64 number (both as in the kernel headers of the NDK); -1: none (ENOSYS,
// logged with the arm64 number).
int64_t arm64_number(uint64_t nr) {
    static const int16_t numbers[]={
        /*0*/206,207,209,210,208,188,189,190,191,192,193,194,195,196,197,198, /*16*/199,79,212,290,291,233,281,32,292,72,294,254,255,16,251,252,
        /*32*/73,259,258,263,266,265,264,166,165,155,-1,137,138,76,77,285, /*48*/269,80,81,161,91,268,260,93,257,3,153,293,179,217,8,0,
        /*64*/1,19,20,17,18,295,296,40,270,271,289,278,275,276,267,262, /*80*/5,162,74,75,277,283,286,287,280,163,125,126,135,60,231,247,
        /*96*/218,272,202,273,274,35,36,38,246,175,176,222,224,225,223,226, /*112*/227,228,229,230,103,101,142,144,145,143,203,204,24,146,147,148,
        /*128*/219,62,200,234,131,130,13,14,127,128,129,15,141,140,169,114, /*144*/106,113,105,117,118,119,120,122,123,100,109,121,124,112,115,116,
        /*160*/63,170,171,97,160,98,95,157,309,96,164,159,39,110,102,107, /*176*/104,108,186,99,240,241,242,243,244,245,68,71,70,69,64,66,
        /*192*/220,65,29,31,30,67,41,53,49,50,43,42,51,52,44,45, /*208*/54,55,48,46,47,187,12,11,25,248,249,250,56,59,9,221,
        /*224*/167,168,10,26,149,150,151,152,27,28,216,237,239,238,256,279, /*240*/297,298,288,299};
    if(nr<sizeof numbers/sizeof numbers[0])return numbers[nr];
    switch(nr) {
    case 260:return 61;case 261:return 302;case 266:return 305;case 267:return 306;case 268:return 308;case 269:return 307;case 270:return 310;case 271:return 311;
    case 272:return 312;case 273:return 313;case 274:return 314;case 275:return 315;case 276:return 316;case 277:return 317;case 278:return 318;case 279:return 319;
    case 280:return 321;case 281:return 322;case 282:return 323;case 283:return 324;case 284:return 325;case 285:return 326;case 286:return 327;case 287:return 328;
    case 291:return 332;case 293:return 334;
    default:return nr>=424 && nr<=460?static_cast<int64_t>(nr):-1;
    }
}
// Open flags that arm64 numbers differently (O_DIRECTORY, O_NOFOLLOW, O_DIRECT, O_LARGEFILE).
int64_t open_flags_to_x86(int64_t f) {
    int64_t r=f&~0x3c000LL;
    if(f&0x4000)r|=0x10000;if(f&0x8000)r|=0x20000;if(f&0x10000)r|=0x4000;if(f&0x20000)r|=0x8000;
    return r;
}
int64_t open_flags_to_arm64(int64_t f) {
    int64_t r=f&~0x3c000LL;
    if(f&0x10000)r|=0x4000;if(f&0x20000)r|=0x8000;if(f&0x4000)r|=0x10000;if(f&0x8000)r|=0x20000;
    return r;
}
struct Arm64Stat {uint64_t dev,ino;uint32_t mode,nlink,uid,gid;uint64_t rdev,pad1;int64_t size;int32_t blksize,pad2;int64_t blocks;LinuxTimespec atime,mtime,ctime;uint32_t unused[2];};
static_assert(sizeof(Arm64Stat)==128,"struct stat (arm64)");
struct Arm64EpollEvent {uint32_t events,pad;uint64_t data;};
struct Arm64Sigcontext {uint64_t fault_address,regs[31],sp,pc,pstate,pad;alignas(16) uint8_t reserved[4096];};
struct Arm64Ucontext {uint64_t flags,link;LinuxStackT stack;uint64_t sigmask;uint8_t unused[120];alignas(16) Arm64Sigcontext mc;};
static_assert(offsetof(Arm64Ucontext,mc)==176 && sizeof(Arm64Sigcontext)==4384,"the kernel's struct ucontext (arm64)");
struct Arm64Fpsimd {uint32_t magic,size,fpsr,fpcr;uint64_t v[64];};  // struct fpsimd_context
struct Arm64SignalFrame {LinuxSiginfo info;Arm64Ucontext uc;uint64_t fp,lr;};
struct Arm64Esr {uint32_t magic,size;uint64_t esr;};                 // struct esr_context
constexpr uint32_t kFpsimdMagic=0x46508001,kEsrMagic=0x45535201;
// svc #0 with x8 = 139: what the kernel's vDSO returns handlers to; unwinders know the two instructions.
uint64_t arm64_sigreturn_code() {
    static const uint64_t code=[]{auto* p=static_cast<uint32_t*>(VirtualAlloc(nullptr,kPage,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        p[0]=0xd2801168u;p[1]=0xd4000001u;const auto at=reinterpret_cast<uint64_t>(p);adr_arm64::add_code(at,at+8);return at;}();
    return code;
}
bool readable_range(uint64_t at,size_t size,bool write=false) {
    const uint64_t end=at+size;if(end<at)return false;
    while(at<end) {
        MEMORY_BASIC_INFORMATION m{};if(!VirtualQuery(reinterpret_cast<void*>(at),&m,sizeof m) || m.State!=MEM_COMMIT)return false;
        const DWORD p=m.Protect&0xff;if((m.Protect&PAGE_GUARD) || p==PAGE_NOACCESS || (write && p!=PAGE_READWRITE && p!=PAGE_WRITECOPY))return false;
        at=reinterpret_cast<uint64_t>(m.BaseAddress)+m.RegionSize;
    }
    return true;
}
// The guest's call chain by its frame records (x29), newest first.
void log_arm64_backtrace(const adr_arm64::State& s) {
    int n=0;char name[256];
    auto line=[&](uint64_t pc){if(!AndroDosAppElfAddressInfo(reinterpret_cast<void*>(pc),name,sizeof name))std::snprintf(name,sizeof name,"0x%llx",static_cast<unsigned long long>(pc));
        logf("ANDRODOS_APP_NATIVE_CRASH   #%02d pc %s",n++,name);};
    line(s.pc);
    uint64_t fp=s.x[29];if(s.x[30])line(s.x[30]);
    for(int i=0;i<30 && fp && !(fp&7) && readable_range(fp,16);++i) {
        const auto* record=reinterpret_cast<const uint64_t*>(fp);
        if(record[1] && record[1]!=s.x[30])line(record[1]);
        if(record[0]<=fp)break;
        fp=record[0];
    }
}
void name_thread_as_windows() {  // ART named the thread for Windows, not through prctl
    if(!t_name[0]) {
        using Get=HRESULT (WINAPI*)(HANDLE,PWSTR*);PWSTR wide=nullptr;
        const auto get=reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"),"GetThreadDescription")));
        if(get && SUCCEEDED(get(GetCurrentThread(),&wide)) && wide){WideCharToMultiByte(CP_UTF8,0,wide,-1,t_name,sizeof t_name-1,nullptr,nullptr);LocalFree(wide);}
        t_name[sizeof t_name-1]=0;
    }
}
// Android's crash report (debuggerd's first lines) in the log; then the process ends as the kernel ends it.
[[noreturn]] void arm64_crash(const adr_arm64::State& s,const FaultSignal& f) {
    name_thread_as_windows();
    logf("ANDRODOS_APP_NATIVE_CRASH signal %d (%s), code %d, fault addr 0x%llx, arm64, thread \"%s\" tid %lu",f.sig,signal_name(f.sig),f.code,
        static_cast<unsigned long long>(f.addr),t_name,GetCurrentThreadId());
    for(int i=0;i<28;i+=4)logf("ANDRODOS_APP_NATIVE_CRASH   x%-2d %016llx  x%-2d %016llx  x%-2d %016llx  x%-2d %016llx",i,static_cast<unsigned long long>(s.x[i]),
        i+1,static_cast<unsigned long long>(s.x[i+1]),i+2,static_cast<unsigned long long>(s.x[i+2]),i+3,static_cast<unsigned long long>(s.x[i+3]));
    logf("ANDRODOS_APP_NATIVE_CRASH   x28 %016llx  x29 %016llx  lr  %016llx  sp  %016llx  pc  %016llx",static_cast<unsigned long long>(s.x[28]),
        static_cast<unsigned long long>(s.x[29]),static_cast<unsigned long long>(s.x[30]),static_cast<unsigned long long>(s.sp),static_cast<unsigned long long>(s.pc));
    log_arm64_backtrace(s);
    logf("ANDRODOS_BIONIC_SIGNAL fatal signal %d (%s) in arm64 app code: the process ends",f.sig,signal_name(f.sig));
    TerminateProcess(GetCurrentProcess(),static_cast<UINT>(128+f.sig));for(;;)Sleep(INFINITE);
}
// Enters the app's handler as arch/arm64/kernel/signal.c does: rt_sigframe and a frame record on
// the stack, x0..x2 the handler's arguments, lr the return trampoline. The run loop goes on there.
bool arm64_enter_handler(adr_arm64::State& s,int64_t sig,const LinuxSiginfo& info,uint64_t fault_address,const KernelSigaction& a,uint64_t esr=0) {
    const bool altstack=(a.flags&kSA_ONSTACK) && !(t_altstack.flags&kSS_DISABLE) && !on_altstack(s.sp);
    const uint64_t top=altstack?t_altstack.sp+t_altstack.size:s.sp;
    const uint64_t at=(top-sizeof(Arm64SignalFrame))&~uint64_t{15};
    if(!readable_range(at,sizeof(Arm64SignalFrame),true))return false;
    auto* frame=reinterpret_cast<Arm64SignalFrame*>(at);std::memset(frame,0,offsetof(Arm64SignalFrame,uc)+offsetof(Arm64Ucontext,mc)+offsetof(Arm64Sigcontext,reserved)+sizeof(Arm64Fpsimd)+sizeof(Arm64Esr)+16);
    frame->info=info;
    Arm64Ucontext& uc=frame->uc;uc.stack=altstack_state(s.sp);
    std::memcpy(uc.mc.regs,s.x,sizeof uc.mc.regs);uc.mc.sp=s.sp;uc.mc.pc=s.pc;uc.mc.pstate=s.pstate;uc.mc.fault_address=fault_address;
    auto* fp=reinterpret_cast<Arm64Fpsimd*>(uc.mc.reserved);
    fp->magic=kFpsimdMagic;fp->size=sizeof(Arm64Fpsimd);fp->fpsr=s.fpsr;fp->fpcr=s.fpcr;std::memcpy(fp->v,s.v,sizeof fp->v);
    if(esr)*reinterpret_cast<Arm64Esr*>(fp+1)={kEsrMagic,sizeof(Arm64Esr),esr};
    frame->fp=s.x[29];frame->lr=s.pc;
    uc.sigmask=enter_handler(sig,a);
    s.x[0]=static_cast<uint64_t>(sig);s.x[1]=reinterpret_cast<uint64_t>(&frame->info);s.x[2]=reinterpret_cast<uint64_t>(&uc);
    s.x[29]=reinterpret_cast<uint64_t>(&frame->fp);s.x[30]=arm64_sigreturn_code();s.sp=at;s.pc=a.handler;
    return true;
}
void arm64_sigreturn(adr_arm64::State& s) {
    const auto* frame=reinterpret_cast<const Arm64SignalFrame*>(s.sp);const Arm64Ucontext& uc=frame->uc;
    std::memcpy(s.x,uc.mc.regs,sizeof s.x);s.sp=uc.mc.sp;s.pc=uc.mc.pc;s.pstate=static_cast<uint32_t>(uc.mc.pstate)&0xf0000000u;
    const auto* fp=reinterpret_cast<const Arm64Fpsimd*>(uc.mc.reserved);
    if(fp->magic==kFpsimdMagic && fp->size==sizeof(Arm64Fpsimd)){s.fpsr=fp->fpsr;s.fpcr=fp->fpcr;std::memcpy(s.v,fp->v,sizeof s.v);}
    t_sigmask=uc.sigmask&~(sigbit(9)|sigbit(19));
}
void arm64_deliver_pending(adr_arm64::State& s) {
    if(!signal_waiting())return;
    const int64_t sig=__builtin_ctzll(t_pending&~t_sigmask)+1;t_pending&=~sigbit(sig);
    const KernelSigaction a=action_of(sig);
    LinuxSiginfo si{};si.signo=static_cast<int32_t>(sig);si.code=t_pending_code[sig];si.u.kill.pid=t_pending_pid[sig];si.u.kill.uid=kAppUid;
    FaultSignal f;f.sig=static_cast<int>(sig);f.code=si.code;
    if(a.handler==0 || !arm64_enter_handler(s,sig,si,0,a))arm64_crash(s,f);
    log_delivery(sig,si.code,(t_from_other&sigbit(sig))?"from another thread, arm64":"self, arm64");
    // Others that are ready wait for the next system call: rt_sigreturn makes one.
}
// A SIGEV_SIGNAL timer (GHC's run-time system ticks with one): its signal is for the process, so any
// thread may run the handler. This one does nothing else.
void arm32_timer_handler(const KernelSigaction& a,const LinuxSiginfo& si);  // bionic_arm32.inc
[[noreturn]] void arm32_crash(const adr_arm32::State& s,const FaultSignal& f);
void timer_signal_thread(std::shared_ptr<PosixTimer> t,int32_t id) {
    std::strcpy(t_name,"posix-timer");
    while(!t->deleted) {
        const uint64_t seen=ready_generation();LinuxSiginfo si{};
        {std::lock_guard<std::mutex> guard(t->timer.lock);timer_update(t->timer);
         if(t->timer.pending){t->overrun=static_cast<int32_t>(std::min<uint64_t>(t->timer.pending-1,INT32_MAX));t->timer.pending=0;si.signo=t->signo;}}
        if(!si.signo){wait_change(seen,-1);continue;}
        si.code=-2;std::memcpy(si.u.raw,&id,4);std::memcpy(si.u.raw+4,&t->overrun,4);std::memcpy(si.u.raw+8,&t->value,8);  // SI_TIMER
        const KernelSigaction a=action_of(si.signo);
        if(a.handler==1 || (a.handler==0 && default_ignored(si.signo)))continue;
        if(a.handler==0){FaultSignal f;f.sig=si.signo;f.code=si.code;if(adr_arm32::active())arm32_crash(adr_arm32::state(),f);arm64_crash(adr_arm64::state(),f);}
        Arm64Ucontext uc{};uc.mc.pc=a.handler;const uint64_t mask=t_sigmask;
        t_sigmask|=a.mask|sigbit(si.signo);
        if(adr_arm32::active())arm32_timer_handler(a,si);else adr_arm64::call(a.handler,si.signo,&si,&uc);
        t_sigmask=mask;
    }
}
// A fault of translated code: a signal to the app's handler, or the crash report.
void arm64_stopped(adr_arm64::State& s,const AndroDosArmStop& stop) {
    FaultSignal f;uint64_t esr=0;
    if(stop.kind==ADR_ARM_STOP_ILLEGAL){f.sig=4;f.code=1;f.addr=s.pc;}            // ILL_ILLOPC
    else if(stop.kind==ADR_ARM_STOP_BREAKPOINT){f.sig=5;f.code=1;f.addr=s.pc;}    // TRAP_BRKPT
    else {
        EXCEPTION_RECORD r{};r.ExceptionCode=EXCEPTION_ACCESS_VIOLATION;r.NumberParameters=2;
        r.ExceptionInformation[0]=stop.execute?8:stop.write?1:0;r.ExceptionInformation[1]=stop.address;
        CONTEXT c{};c.Rip=s.pc;f=fault_signal(r,c);
        // ESR_EL1: instruction or data abort from EL0, WnR, and a translation or permission fault of level 3.
        esr=(uint64_t{stop.execute?0x20u:0x24u}<<26)|(1u<<25)|(stop.write?1u<<6:0)|(f.code==2?0xfu:0x7u);
    }
    const KernelSigaction a=action_of(f.sig);
    if(a.handler<=1 || (t_sigmask&sigbit(f.sig)))arm64_crash(s,f);
    LinuxSiginfo si{};si.signo=f.sig;si.code=f.code;si.u.addr=f.addr;
    adr_arm64::State before=s;
    if(!arm64_enter_handler(s,f.sig,si,f.addr,a,esr))arm64_crash(before,f);
    log_delivery(f.sig,f.code,"fault, arm64");
}
// ---- threads
struct Arm64CloneStart {adr_arm64::State state;uint64_t flags;int* child_tid;HANDLE ready;};
DWORD WINAPI arm64_child_main(void* raw) {
    auto* start=static_cast<Arm64CloneStart*>(raw);
    auto* record=new ThreadRecord;t_record=record;
    auto* tib=reinterpret_cast<NT_TIB*>(NtCurrentTeb());
    record->stack_base=reinterpret_cast<ULONG_PTR>(tib->StackBase);record->stack_limit=reinterpret_cast<ULONG_PTR>(tib->StackLimit);
    record->deallocation_stack=teb_deallocation_stack();
    const int tid=static_cast<int>(GetCurrentThreadId());
    if(start->flags&kCLONE_CHILD_SETTID)__atomic_store_n(start->child_tid,tid,__ATOMIC_SEQ_CST);
    if(start->flags&kCLONE_CHILD_CLEARTID)record->clear_tid=start->child_tid;
    const adr_arm64::State state=start->state;const HANDLE ready=start->ready;
    set_thread_pointer(reinterpret_cast<void*>(state.tpidr));  // "has bionic's thread structures" for ensure_thread
    SetEvent(ready);  // start is the parent's again
    adr_arm64::run_thread(state);
}
// The guest runs on the stack bionic allocated; the Windows thread's own stack holds the translator
// and the host functions it calls (JNI, Java code): the size of a Java thread's.
int64_t arm64_clone(const adr_arm64::State& s) {
    const uint64_t flags=s.x[0],stack=s.x[1],thread_flags=kCLONE_VM|kCLONE_FS|kCLONE_FILES|kCLONE_SIGHAND|kCLONE_THREAD;
    if((flags&thread_flags)!=thread_flags || (flags&kCLONE_VFORK) || !stack) {
        char what[48];std::snprintf(what,sizeof what,"flags=0x%llx (only threads)",static_cast<unsigned long long>(flags));return unimplemented(56,what);
    }
    Arm64CloneStart start{s,flags,reinterpret_cast<int*>(s.x[4]),CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    start.state.x[0]=0;start.state.sp=stack;if(flags&kCLONE_SETTLS)start.state.tpidr=s.x[3];
    DWORD tid=0;HANDLE thread=start.ready?CreateThread(nullptr,2*1024*1024,arm64_child_main,&start,CREATE_SUSPENDED|STACK_SIZE_PARAM_IS_A_RESERVATION,&tid):nullptr;
    if(!thread){if(start.ready)CloseHandle(start.ready);return -kEAGAIN;}
    if(flags&kCLONE_PARENT_SETTID)__atomic_store_n(reinterpret_cast<int*>(s.x[2]),static_cast<int>(tid),__ATOMIC_SEQ_CST);
    ResumeThread(thread);WaitForSingleObject(start.ready,INFINITE);CloseHandle(start.ready);CloseHandle(thread);
    return static_cast<int64_t>(tid);
}
// ---- system calls
int64_t arm64_call(adr_arm64::State& s,int64_t nr) {
    SyscallFrame f{};f.nr=nr;f.rdi=s.x[0];f.rsi=s.x[1];f.rdx=static_cast<int64_t>(s.x[2]);f.r10=static_cast<int64_t>(s.x[3]);f.r8=static_cast<int64_t>(s.x[4]);f.r9=static_cast<int64_t>(s.x[5]);
    switch(nr) {
    case 257:f.rdx=open_flags_to_x86(f.rdx);return dispatch(&f);  // openat
    case 293:f.rsi=static_cast<uint64_t>(open_flags_to_x86(static_cast<int64_t>(f.rsi)));return dispatch(&f);  // pipe2
    case 264:f.nr=316;f.r8=0;return dispatch(&f);  // renameat, as renameat2 without flags
    case 72: {  // fcntl
        if(f.rsi==4)f.rdx=open_flags_to_x86(f.rdx);
        const int64_t r=dispatch(&f);
        return f.rsi==3 && r>=0?open_flags_to_arm64(r):r;
    }
    case 5:case 262: {  // fstat, newfstatat
        const uint64_t out=nr==5?f.rsi:static_cast<uint64_t>(f.rdx);if(!out)return -kEFAULT;
        LinuxStat x{};if(nr==5)f.rsi=reinterpret_cast<uint64_t>(&x);else f.rdx=reinterpret_cast<int64_t>(&x);
        if(const int64_t r=dispatch(&f))return r;
        Arm64Stat a{};a.dev=x.dev;a.ino=x.ino;a.mode=x.mode;a.nlink=static_cast<uint32_t>(x.nlink);a.uid=x.uid;a.gid=x.gid;a.rdev=x.rdev;a.size=x.size;
        a.blksize=static_cast<int32_t>(x.blksize);a.blocks=x.blocks;a.atime=x.atime;a.mtime=x.mtime;a.ctime=x.ctime;
        std::memcpy(reinterpret_cast<void*>(out),&a,sizeof a);return 0;
    }
    case 233: {  // epoll_ctl
        LinuxEpollEvent e{};const auto* in=reinterpret_cast<const Arm64EpollEvent*>(s.x[3]);
        if(in){e.events=in->events;e.data=in->data;f.r10=reinterpret_cast<int64_t>(&e);}
        return dispatch(&f);
    }
    case 281:case 441: {  // epoll_pwait, epoll_pwait2
        const int64_t room=static_cast<int32_t>(f.rdx);if(room<=0 || !f.rsi)return room<=0?-kEINVAL:-kEFAULT;
        std::vector<LinuxEpollEvent> events(static_cast<size_t>(std::min<int64_t>(room,1024)));
        auto* out=reinterpret_cast<Arm64EpollEvent*>(f.rsi);
        f.rsi=reinterpret_cast<uint64_t>(events.data());f.rdx=static_cast<int64_t>(events.size());
        const int64_t n=dispatch(&f);
        for(int64_t i=0;i<n;++i)out[i]={events[i].events,0,events[i].data};
        return n;
    }
    case 63: {const int64_t r=dispatch(&f);if(!r)std::strcpy(ptr<LinuxUtsname>(static_cast<int64_t>(s.x[0]))->machine,"aarch64");return r;}  // uname
    case 157:  // prctl: no tagged addresses at this kernel's interface, so bionic's malloc does not tag
        if(s.x[0]==55 || s.x[0]==56)return -kEINVAL;
        return dispatch(&f);
    // ---- memory: executable for the guest only (translated), never for the host CPU
    case 9: {  // mmap
        const int64_t prot=f.rdx;f.rdx=prot&3;
        const int64_t r=dispatch(&f);
        if(r>=0 || r<-4095){const uint64_t at=static_cast<uint64_t>(r),end=at+round_up(static_cast<size_t>(s.x[1]),kPage);if(prot&4)adr_arm64::add_code(at,end);else adr_arm64::remove_code(at,end);}
        return r;
    }
    case 10: {  // mprotect
        const int64_t prot=f.rdx;f.rdx=prot&3;
        const int64_t r=dispatch(&f);
        if(!r){const uint64_t end=s.x[0]+round_up(static_cast<size_t>(s.x[1]),kPage);if(prot&4)adr_arm64::add_code(s.x[0],end);else adr_arm64::remove_code(s.x[0],end);}
        return r;
    }
    case 11:case 25: {  // munmap, mremap
        const uint64_t at=s.x[0],end=at+round_up(static_cast<size_t>(s.x[1]),kPage);const bool code=nr==25 && adr_arm64::is_code(at);
        adr_arm64::remove_code(at,end);
        t_guest_sp=1;  // the calling thread does not run on guest memory: its stack may go at once
        const int64_t r=dispatch(&f);t_guest_sp=0;
        if(code && (r>=0 || r<-4095))adr_arm64::add_code(static_cast<uint64_t>(r),static_cast<uint64_t>(r)+round_up(static_cast<size_t>(s.x[2]),kPage));
        return r;
    }
    case 131:{t_guest_sp=s.sp;const int64_t r=dispatch(&f);t_guest_sp=0;return r;}  // sigaltstack
    case 60:  // exit: the thread ends
        if(t_record){t_record->exit_status=static_cast<int>(s.x[0]);end_thread();finish_child(t_record);}
        return dispatch(&f);
    default:return dispatch(&f);
    }
}
void arm64_system_call(adr_arm64::State& s) {
    static const bool trace=[]{wchar_t v[4]{};return GetEnvironmentVariableW(L"ANDRODOS_BIONIC_TRACE",v,4)==1 && v[0]==L'1';}();
    const uint64_t number=s.x[8];
    if(number==139){arm64_sigreturn(s);arm64_deliver_pending(s);return;}
    const uint64_t first=s.x[0];int64_t result;
    if(number==220)result=arm64_clone(s);
    else {
        const int64_t nr=arm64_number(number);
        self_target();
        try {InterruptibleScope scope;result=nr<0?-kENOSYS:arm64_call(s,nr);}
        catch(const Interrupted&) {
            // The svc again, after the handler: its frame gets this state.
            if(!signal_waiting() || starts_again(nr)){s.pc-=4;s.x[0]=first;arm64_deliver_pending(s);return;}
            result=-kEINTR;
        } catch(...) {result=-kENOMEM;}
        if(nr<0)logf("ANDRODOS_BIONIC_UNIMPLEMENTED arm64 system call %llu",static_cast<unsigned long long>(number));
        if(trace)std::fprintf(stderr,"ANDRODOS_BIONIC_TRACE tid=%lu %s(0x%llx, 0x%llx, 0x%llx, 0x%llx) = %lld\n",GetCurrentThreadId(),syscall_name(nr),
            static_cast<unsigned long long>(s.x[0]),static_cast<unsigned long long>(s.x[1]),static_cast<unsigned long long>(s.x[2]),static_cast<unsigned long long>(s.x[3]),static_cast<long long>(result));
    }
    s.x[0]=static_cast<uint64_t>(result);
    arm64_deliver_pending(s);
}
void arm64_fatal(const char* message){die("%s",message);}
