// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The Linux kernel's side of 32-bit ARM app code (docs/ARM-TRANSLATION.md): part of
// bionic_runtime.cpp, inside its unnamed namespace, after bionic_arm64.inc. A system call of the guest
// arrives with the ARM EABI's number and layouts and goes to the same dispatcher as an x86-64 one, as the
// compat layer of a 64-bit Linux kernel does it.

// ARM EABI number -> x86_64 number of the same call (the kernel headers of the NDK); -1: none. The calls
// whose arguments differ are done by arm32_call before this table is asked. The *_time64 calls, and the ID
// calls that end in 32, have the arguments of the x86_64 ones.
int64_t arm32_number(uint32_t nr) {
    static const int16_t numbers[]={
        /*0*/219,60,57,0,1,2,3,-1,85,86,87,59,80,201,133,90,
        /*16*/94,-1,-1,8,39,165,166,105,102,-1,101,37,-1,34,132,-1,
        /*32*/-1,21,-1,-1,162,62,82,83,84,32,22,100,-1,12,106,104,
        /*48*/-1,107,108,163,166,-1,16,72,-1,109,-1,-1,95,161,136,33,
        /*64*/110,111,112,-1,-1,-1,113,114,-1,-1,170,160,97,98,96,164,
        /*80*/115,116,23,88,-1,89,134,167,169,-1,9,11,76,77,91,93,
        /*96*/140,141,-1,137,138,-1,-1,103,38,36,4,6,5,-1,-1,153,
        /*112*/-1,-1,61,168,99,-1,74,-1,56,171,63,-1,159,10,-1,-1,
        /*128*/175,176,-1,179,121,81,-1,139,135,-1,122,123,-1,78,-1,73,
        /*144*/26,19,20,124,75,156,149,150,151,152,142,143,144,145,24,146,
        /*160*/147,148,35,25,117,118,-1,-1,7,180,119,120,157,15,13,14,
        /*176*/127,128,129,130,17,18,92,79,125,126,131,40,-1,-1,58,-1,
        /*192*/-1,-1,-1,-1,-1,-1,94,102,104,107,108,113,114,115,116,93,
        /*208*/117,118,119,120,92,105,106,122,123,217,155,27,28,-1,-1,-1,
        /*224*/186,187,188,189,190,191,192,193,194,195,196,197,198,199,200,-1,
        /*240*/202,203,204,206,207,208,209,210,231,212,213,233,232,216,-1,-1,
        /*256*/218,222,223,224,225,226,227,228,229,230,-1,-1,234,235,-1,-1,
        /*272*/-1,-1,240,241,242,243,244,245,247,41,49,42,50,43,51,52,
        /*288*/53,-1,44,-1,45,48,54,55,46,47,65,64,66,69,70,68,
        /*304*/71,30,67,29,31,248,249,250,220,236,251,252,253,254,255,237,
        /*320*/239,238,257,258,259,260,261,-1,263,264,265,266,267,268,269,270,
        /*336*/271,272,273,274,275,-1,276,278,279,309,281,246,280,282,283,284,
        /*352*/285,286,287,289,290,291,292,293,294,295,296,297,298,299,288,300,
        /*368*/301,302,303,304,305,306,307,308,310,311,312,313,314,315,316,317,
        /*384*/318,319,321,322,323,324,325,326,327,328,329,330,331,332,334,333,
        /*400*/256,320,-1,228,-1,-1,229,230,224,223,287,286,280,-1,271,-1,
        /*416*/-1,-1,-1,-1,-1,128,202,-1};
    switch(nr) {  // done by arm32_call: the number tells the trace, and whether the call starts again after a signal
    case 140:return 8;case 142:return 23;case 191:return 97;case 192:return 9;case 193:return 76;case 194:return 77;case 195:return 4;case 196:return 6;case 197:return 5;
    case 221:return 72;case 266:return 137;case 267:return 138;case 270:return 221;case 289:return 44;case 291:return 45;case 327:return 262;case 413:return 270;case 417:return 299;
    default:break;
    }
    if(nr<sizeof numbers/sizeof numbers[0])return numbers[nr];
    return nr<=460?static_cast<int64_t>(nr):-1;
}
struct Iovec32 {uint32_t base,length;};
struct Timespec32 {int32_t sec,nsec;};
struct Itimerspec32 {Timespec32 interval,value;};
struct Stat32 {uint64_t dev;uint32_t pad0,ino32,mode,nlink,uid,gid;uint64_t rdev;uint32_t pad3[2];int64_t size;uint32_t blksize,pad4;uint64_t blocks;uint32_t atime,atime_nsec,mtime,mtime_nsec,ctime,ctime_nsec;uint64_t ino;};
static_assert(offsetof(Stat32,size)==48 && offsetof(Stat32,blocks)==64 && offsetof(Stat32,ino)==96 && sizeof(Stat32)==104,"struct stat64 (arm)");
struct Statfs32 {uint32_t type,bsize;uint64_t blocks,bfree,bavail,files,ffree;int32_t fsid[2];uint32_t namelen,frsize,flags,spare[4];} __attribute__((packed));
static_assert(sizeof(Statfs32)==84,"struct statfs64 (arm)");
struct Flock32 {int16_t type,whence;int32_t start,len,pid;};
struct Msghdr32 {uint32_t name,namelen,iov,iovlen,control,controllen;int32_t flags;};
struct Mmsghdr32 {Msghdr32 hdr;uint32_t len;};
struct Cmsg32 {uint32_t length;int32_t level,type;};
struct Sigaction32 {uint32_t handler,flags,restorer,mask[2];};
struct StackT32 {uint32_t sp;int32_t flags;uint32_t size;};
struct Siginfo32 {int32_t signo,error,code;uint32_t fields[29];};
struct Sigevent32 {uint32_t value;int32_t signo,notify,tid,pad[12];};
struct Sysinfo32 {int32_t uptime;uint32_t loads[3],totalram,freeram,sharedram,bufferram,totalswap,freeswap;uint16_t procs,pad;uint32_t totalhigh,freehigh,mem_unit;char f[8];};
static_assert(sizeof(Siginfo32)==128 && sizeof(Sysinfo32)==64 && sizeof(Sigevent32)==64,"kernel structures (arm)");
struct Sigcontext32 {uint32_t trap_no,error_code,oldmask,r[16],cpsr,fault_address;};
struct VfpFrame32 {uint32_t magic,size;uint64_t d[32];uint32_t fpscr,fpexc,fpinst,fpinst2;};
struct Ucontext32 {uint32_t flags,link;StackT32 stack;Sigcontext32 mc;uint32_t sigmask[2];uint32_t unused[30];alignas(8) uint32_t registers[128];};
static_assert(offsetof(Ucontext32,sigmask)==104 && offsetof(Ucontext32,registers)==232 && sizeof(VfpFrame32)==280,"the kernel's struct ucontext (arm)");
struct SignalFrame32 {Ucontext32 uc;uint32_t retcode[4];};          // sigreturn's
struct RtSignalFrame32 {Siginfo32 info;SignalFrame32 frame;};       // rt_sigreturn's
constexpr uint32_t kVfpMagic=0x56465001,kVfpSize=288,kArm32Thumb=1u<<5,kArm32ItBits=0x0600fc00u;

template <class T> T* low(uint32_t address){return reinterpret_cast<T*>(static_cast<uintptr_t>(address));}
uint64_t join(const uint32_t (&w)[2]){return w[0]|(static_cast<uint64_t>(w[1])<<32);}
template <class... A> int64_t linux_call(int64_t nr,A... a) {
    int64_t v[6]={(int64_t)(a)...};SyscallFrame f{};f.nr=nr;f.rdi=static_cast<uint64_t>(v[0]);f.rsi=static_cast<uint64_t>(v[1]);f.rdx=v[2];f.r10=v[3];f.r8=v[4];f.r9=v[5];
    return dispatch(&f);
}
LinuxTimespec wide(const Timespec32& t){return {t.sec,t.nsec};}
Timespec32 narrow(const LinuxTimespec& t){return {static_cast<int32_t>(t.sec),static_cast<int32_t>(t.nsec)};}
void siginfo_to_arm32(const LinuxSiginfo& from,Siginfo32& to) {
    std::memset(&to,0,sizeof to);to.signo=from.signo;to.error=from.error;to.code=from.code;
    if(from.code>0 && (from.signo==4 || from.signo==5 || from.signo==7 || from.signo==8 || from.signo==11)){to.fields[0]=static_cast<uint32_t>(from.u.addr);return;}
    std::memcpy(to.fields,from.u.raw,12);  // the process and user, or a timer's ID and overrun, then the value
}
// ---- the crash report
// The app's call chain: the addresses on the guest stack that follow a call, the newest first (32-bit
// code has no common frame records; some may be left over from earlier calls).
void log_arm32_backtrace(const adr_arm32::State& s) {
    int n=0;char name[256];
    auto line=[&](uint32_t pc){if(!AndroDosAppElfAddressInfo(low<void>(pc),name,sizeof name))std::snprintf(name,sizeof name,"0x%x",pc);
        logf("ANDRODOS_APP_NATIVE_CRASH   #%02d pc %s",n++,name);};
    auto after_call=[](uint32_t value) {
        const uint32_t pc=value&~1u;if(pc<4 || !adr_arm64::is_code(pc-4) || !adr_arm64::is_code(pc-1))return false;
        if(value&1) {
            const uint16_t a=*low<uint16_t>(pc-4),b=*low<uint16_t>(pc-2);
            return ((a&0xf800)==0xf000 && ((b&0xd000)==0xd000 || (b&0xd001)==0xc000)) || (b&0xff87)==0x4780;
        }
        const uint32_t w=(pc&3)?0:*low<uint32_t>(pc-4);
        return (w&0x0f000000)==0x0b000000 || (w&0xfe000000)==0xfa000000 || (w&0x0ffffff0)==0x012fff30;
    };
    line(s.r[15]);if(after_call(s.r[14]))line(s.r[14]&~1u);
    uint64_t at=s.r[13]&~3u;
    for(int looked=0;looked<8192 && n<30;++looked,at+=4) {
        if((looked==0 || !(at&4095)) && !readable_range(at,4))break;
        if(const uint32_t value=*low<uint32_t>(static_cast<uint32_t>(at));value!=s.r[14] && after_call(value))line(value&~1u);
    }
}
[[noreturn]] void arm32_crash(const adr_arm32::State& s,const FaultSignal& f) {
    name_thread_as_windows();
    logf("ANDRODOS_APP_NATIVE_CRASH signal %d (%s), code %d, fault addr 0x%llx, arm, thread \"%s\" tid %lu",f.sig,signal_name(f.sig),f.code,
        static_cast<unsigned long long>(f.addr),t_name,GetCurrentThreadId());
    for(int i=0;i<16;i+=4)logf("ANDRODOS_APP_NATIVE_CRASH   r%-2d %08x  r%-2d %08x  r%-2d %08x  r%-2d %08x",i,s.r[i],i+1,s.r[i+1],i+2,s.r[i+2],i+3,s.r[i+3]);
    logf("ANDRODOS_APP_NATIVE_CRASH   cpsr %08x (%s)",s.cpsr,(s.cpsr&kArm32Thumb)?"Thumb":"ARM");
    log_arm32_backtrace(s);
    logf("ANDRODOS_BIONIC_SIGNAL fatal signal %d (%s) in arm app code: the process ends",f.sig,signal_name(f.sig));
    TerminateProcess(GetCurrentProcess(),static_cast<UINT>(128+f.sig));for(;;)Sleep(INFINITE);
}
// What handlers return to when the app gave no restorer: the kernel's own two instructions, for each frame.
uint32_t arm32_sigreturn_code(bool rt) {
    static const uint32_t code=[]{auto* p=static_cast<uint32_t*>(adr_arm32::low_reserve(kPage,MEM_COMMIT,PAGE_READWRITE));if(!p)die("no memory below 4 GB for the signal trampoline");
        p[0]=0xe3a07077u;p[1]=0xef000000u;p[2]=0xe3a070adu;p[3]=0xef000000u;const auto at=static_cast<uint32_t>(reinterpret_cast<uint64_t>(p));adr_arm64::add_code(at,at+16);return at;}();
    return code+(rt?8:0);
}
// ---- signal frames (arch/arm/kernel/signal.c)
bool arm32_enter_handler(adr_arm32::State& s,int64_t sig,const LinuxSiginfo& info,uint64_t fault_address,const KernelSigaction& a,uint32_t error=0) {
    const bool altstack=(a.flags&kSA_ONSTACK) && !(t_altstack.flags&kSS_DISABLE) && !on_altstack(s.r[13]);
    const bool rt=a.flags&kSA_SIGINFO;const size_t size=rt?sizeof(RtSignalFrame32):sizeof(SignalFrame32);
    const uint64_t top=altstack?t_altstack.sp+t_altstack.size:s.r[13];
    const uint64_t at=(top-size)&~uint64_t{7};
    if(at>=top || !readable_range(at,size,true))return false;
    std::memset(low<void>(static_cast<uint32_t>(at)),0,size);
    auto* rt_frame=low<RtSignalFrame32>(static_cast<uint32_t>(at));auto* frame=rt?&rt_frame->frame:low<SignalFrame32>(static_cast<uint32_t>(at));
    Ucontext32& uc=frame->uc;const LinuxStackT stack=altstack_state(s.r[13]);
    uc.stack={static_cast<uint32_t>(stack.sp),stack.flags,static_cast<uint32_t>(stack.size)};
    std::memcpy(uc.mc.r,s.r,sizeof uc.mc.r);uc.mc.cpsr=s.cpsr;uc.mc.fault_address=static_cast<uint32_t>(fault_address);uc.mc.error_code=error;uc.mc.trap_no=error?14:0;
    auto* vfp=reinterpret_cast<VfpFrame32*>(uc.registers);vfp->magic=kVfpMagic;vfp->size=kVfpSize;std::memcpy(vfp->d,s.d,sizeof vfp->d);vfp->fpscr=s.fpscr;vfp->fpexc=1u<<30;
    const uint64_t mask=enter_handler(sig,a);uc.sigmask[0]=uc.mc.oldmask=static_cast<uint32_t>(mask);uc.sigmask[1]=static_cast<uint32_t>(mask>>32);
    s.r[0]=static_cast<uint32_t>(sig);
    if(rt){siginfo_to_arm32(info,rt_frame->info);s.r[1]=static_cast<uint32_t>(at);s.r[2]=static_cast<uint32_t>(reinterpret_cast<uint64_t>(&uc));}
    constexpr uint64_t kSA_RESTORER=0x04000000;
    s.r[14]=(a.flags&kSA_RESTORER)?static_cast<uint32_t>(a.restorer):arm32_sigreturn_code(rt);
    const auto handler=static_cast<uint32_t>(a.handler);
    s.cpsr=(s.cpsr&~(kArm32ItBits|kArm32Thumb))|((handler&1)?kArm32Thumb:0);
    s.r[13]=static_cast<uint32_t>(at);s.r[15]=handler&~((handler&1)?1u:3u);
    return true;
}
void arm32_sigreturn(adr_arm32::State& s,bool rt) {
    const Ucontext32& uc=rt?low<RtSignalFrame32>(s.r[13])->frame.uc:low<SignalFrame32>(s.r[13])->uc;
    const uint64_t mask=join(uc.sigmask);const auto* vfp=reinterpret_cast<const VfpFrame32*>(uc.registers);
    if(vfp->magic==kVfpMagic && vfp->size==kVfpSize){std::memcpy(s.d,vfp->d,sizeof s.d);s.fpscr=vfp->fpscr;}
    std::memcpy(s.r,uc.mc.r,sizeof s.r);
    s.cpsr=(uc.mc.cpsr&(0xf80f0000u|kArm32ItBits|kArm32Thumb))|0x10;s.r[15]&=~((s.cpsr&kArm32Thumb)?1u:3u);
    t_sigmask=mask&~(sigbit(9)|sigbit(19));
}
void arm32_deliver_pending(adr_arm32::State& s) {
    if(!signal_waiting())return;
    const int64_t sig=__builtin_ctzll(t_pending&~t_sigmask)+1;t_pending&=~sigbit(sig);
    const KernelSigaction a=action_of(sig);
    LinuxSiginfo si{};si.signo=static_cast<int32_t>(sig);si.code=t_pending_code[sig];si.u.kill.pid=t_pending_pid[sig];si.u.kill.uid=kAppUid;
    FaultSignal f;f.sig=static_cast<int>(sig);f.code=si.code;
    if(a.handler==0 || !arm32_enter_handler(s,sig,si,0,a))arm32_crash(s,f);
    log_delivery(sig,si.code,(t_from_other&sigbit(sig))?"from another thread, arm":"self, arm");
}
// The handler of a SIGEV_SIGNAL timer (timer_signal_thread), on a thread of its own.
void arm32_timer_handler(const KernelSigaction& a,const LinuxSiginfo& si) {
    static const auto frames=[]{return adr_arm32::low_reserve(65536,MEM_COMMIT,PAGE_READWRITE);};
    thread_local auto* frame=static_cast<RtSignalFrame32*>(frames());if(!frame)return;
    std::memset(frame,0,sizeof *frame);siginfo_to_arm32(si,frame->info);frame->frame.uc.mc.r[15]=static_cast<uint32_t>(a.handler);
    adr_arm32::call(static_cast<uint32_t>(a.handler),si.signo,&frame->info,&frame->frame.uc);
}
void arm32_stopped(adr_arm32::State& s,const AndroDosArmStop& stop) {
    FaultSignal f;uint32_t error=0;
    if(stop.kind==ADR_ARM_STOP_ILLEGAL){f.sig=4;f.code=1;f.addr=s.r[15];}          // ILL_ILLOPC
    else if(stop.kind==ADR_ARM_STOP_BREAKPOINT){f.sig=5;f.code=1;f.addr=s.r[15];}  // TRAP_BRKPT
    else {
        EXCEPTION_RECORD r{};r.ExceptionCode=EXCEPTION_ACCESS_VIOLATION;r.NumberParameters=2;
        r.ExceptionInformation[0]=stop.execute?8:stop.write?1:0;r.ExceptionInformation[1]=stop.address;
        CONTEXT c{};c.Rip=s.r[15];f=fault_signal(r,c);
        error=(f.code==2?0xfu:0x7u)|(stop.write?1u<<11:0);  // the fault status: a page's permission or translation, and a write
    }
    const KernelSigaction a=action_of(f.sig);
    if(a.handler<=1 || (t_sigmask&sigbit(f.sig)))arm32_crash(s,f);
    LinuxSiginfo si{};si.signo=f.sig;si.code=f.code;si.u.addr=f.addr;
    const adr_arm32::State before=s;
    if(!arm32_enter_handler(s,f.sig,si,f.addr,a,error))arm32_crash(before,f);
    log_delivery(f.sig,f.code,"fault, arm");
}
// ---- threads
struct Arm32CloneStart {adr_arm32::State state;uint32_t flags;int* child_tid;HANDLE ready;};
DWORD WINAPI arm32_child_main(void* raw) {
    auto* start=static_cast<Arm32CloneStart*>(raw);
    auto* record=new ThreadRecord;t_record=record;
    auto* tib=reinterpret_cast<NT_TIB*>(NtCurrentTeb());
    record->stack_base=reinterpret_cast<ULONG_PTR>(tib->StackBase);record->stack_limit=reinterpret_cast<ULONG_PTR>(tib->StackLimit);
    record->deallocation_stack=teb_deallocation_stack();
    const int tid=static_cast<int>(GetCurrentThreadId());
    if(start->flags&kCLONE_CHILD_SETTID)__atomic_store_n(start->child_tid,tid,__ATOMIC_SEQ_CST);
    if(start->flags&kCLONE_CHILD_CLEARTID)record->clear_tid=start->child_tid;
    const adr_arm32::State state=start->state;const HANDLE ready=start->ready;
    set_thread_pointer(low<void>(state.tpidruro));
    SetEvent(ready);  // start is the parent's again
    adr_arm32::run_thread(state);
}
int64_t arm32_clone(const adr_arm32::State& s) {
    const uint32_t flags=s.r[0],stack=s.r[1],thread_flags=kCLONE_VM|kCLONE_FS|kCLONE_FILES|kCLONE_SIGHAND|kCLONE_THREAD;
    if((flags&thread_flags)!=thread_flags || (flags&kCLONE_VFORK) || !stack) {
        char what[48];std::snprintf(what,sizeof what,"flags=0x%x (only threads)",flags);return unimplemented(56,what);
    }
    Arm32CloneStart start{s,flags,low<int>(s.r[4]),CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    start.state.r[0]=0;start.state.r[13]=stack;if(flags&kCLONE_SETTLS)start.state.tpidruro=s.r[3];
    DWORD tid=0;HANDLE thread=start.ready?CreateThread(nullptr,2*1024*1024,arm32_child_main,&start,CREATE_SUSPENDED|STACK_SIZE_PARAM_IS_A_RESERVATION,&tid):nullptr;
    if(!thread){if(start.ready)CloseHandle(start.ready);return -kEAGAIN;}
    if(flags&kCLONE_PARENT_SETTID)__atomic_store_n(low<int>(s.r[2]),static_cast<int>(tid),__ATOMIC_SEQ_CST);
    ResumeThread(thread);WaitForSingleObject(start.ready,INFINITE);CloseHandle(start.ready);CloseHandle(thread);
    return static_cast<int64_t>(tid);
}
// ---- messages: struct msghdr, its iovecs and its control data both ways
struct Message32 {
    LinuxMsghdr m{};std::vector<IoVecL> iov;std::vector<uint8_t> control;
    int64_t from(const Msghdr32& g,bool sending) {
        if(g.iovlen>1024)return -kEMSGSIZE;
        m.name=low<void>(g.name);m.namelen=g.namelen;m.flags=g.flags;
        const auto* v=low<const Iovec32>(g.iov);
        for(uint32_t i=0;i<g.iovlen;++i)iov.push_back({low<void>(v[i].base),v[i].length});
        m.iov=iov.data();m.iovlen=iov.size();
        if(!g.control || !g.controllen)return 0;
        if(!sending){control.resize(g.controllen+12);m.control=control.data();m.controllen=control.size();return 0;}  // room for the same with longer headers
        const auto* base=low<const uint8_t>(g.control);
        for(uint32_t at=0;at+sizeof(Cmsg32)<=g.controllen;) {
            Cmsg32 c;std::memcpy(&c,base+at,sizeof c);if(c.length<sizeof c || c.length>g.controllen-at)return -kEINVAL;
            const size_t size=c.length-sizeof c,to=control.size();control.resize(to+round_up(sizeof(LinuxCmsg)+size,8));
            const LinuxCmsg out{sizeof(LinuxCmsg)+size,c.level,c.type};std::memcpy(control.data()+to,&out,sizeof out);std::memcpy(control.data()+to+sizeof out,base+at+sizeof c,size);
            at+=static_cast<uint32_t>(round_up(c.length,4));
        }
        m.control=control.data();m.controllen=control.size();return 0;
    }
    void back(Msghdr32& g) {
        g.namelen=m.namelen;g.flags=m.flags;uint32_t used=0;auto* base=low<uint8_t>(g.control);
        for(uint64_t at=0;m.control && at+sizeof(LinuxCmsg)<=m.controllen;) {
            LinuxCmsg c;std::memcpy(&c,control.data()+at,sizeof c);if(c.length<sizeof c)break;
            const uint8_t* data=control.data()+at+sizeof c;size_t size=c.length-sizeof c;at+=round_up(c.length,8);
            const size_t room=g.controllen-used>=sizeof(Cmsg32)?g.controllen-used-sizeof(Cmsg32):0;
            if(size>room) {
                g.flags|=kMSG_CTRUNC;const size_t fits=c.level==1 && c.type==kSCM_RIGHTS?room&~size_t{3}:0;
                if(c.level==1 && c.type==kSCM_RIGHTS)for(size_t i=fits;i+4<=size;i+=4){int32_t fd;std::memcpy(&fd,data+i,4);linux_call(3,fd);}
                size=fits;if(!size)continue;
            }
            const Cmsg32 out{static_cast<uint32_t>(sizeof(Cmsg32)+size),c.level,c.type};
            std::memcpy(base+used,&out,sizeof out);std::memcpy(base+used+sizeof out,data,size);
            used=std::min<uint32_t>(g.controllen,used+static_cast<uint32_t>(round_up(out.length,4)));
        }
        g.controllen=used;
    }
};
// ---- system calls
int64_t arm32_stat(int64_t r,const LinuxStat& x,uint32_t to) {
    if(r)return r;
    if(!to)return -kEFAULT;
    // ino_t has 32 bits here, and NTFS puts a file's reuse count above its 48-bit record number: bionic's
    // realpath, which keeps an ino_t and compares it with st_ino, said ENOENT for every file (Qt then
    // had no folder for its plugins, run 51800309633). The low half names one file, as an inode does.
    const uint32_t inode=static_cast<uint32_t>(x.ino)?static_cast<uint32_t>(x.ino):static_cast<uint32_t>(x.ino>>32);
    Stat32 a{};a.dev=x.dev;a.ino32=inode;a.ino=inode;a.mode=x.mode;a.nlink=static_cast<uint32_t>(x.nlink);a.uid=x.uid;a.gid=x.gid;a.rdev=x.rdev;a.size=x.size;
    a.blksize=static_cast<uint32_t>(x.blksize);a.blocks=static_cast<uint64_t>(x.blocks);
    a.atime=static_cast<uint32_t>(x.atime.sec);a.atime_nsec=static_cast<uint32_t>(x.atime.nsec);a.mtime=static_cast<uint32_t>(x.mtime.sec);a.mtime_nsec=static_cast<uint32_t>(x.mtime.nsec);
    a.ctime=static_cast<uint32_t>(x.ctime.sec);a.ctime_nsec=static_cast<uint32_t>(x.ctime.nsec);
    std::memcpy(low<void>(to),&a,sizeof a);return 0;
}
int64_t arm32_map(uint32_t address,uint32_t length,int64_t prot,int64_t flags,int64_t fd,uint64_t offset) {
    const int64_t r=linux_call(9,address,length,prot&3,flags,fd,offset);
    if(r>=0 || r<-4095){const uint64_t at=static_cast<uint64_t>(r),end=at+round_up(length,kPage);if(prot&4)adr_arm64::add_code(at,end);else adr_arm64::remove_code(at,end);}
    return r;
}
// Calls that read one timespec and may write another.
struct Times32 {
    LinuxTimespec in[2]{};
    const LinuxTimespec* get(uint32_t address,int count=1) {
        if(!address)return nullptr;
        for(int i=0;i<count;++i)in[i]=wide(low<const Timespec32>(address)[i]);
        return in;
    }
};
int64_t arm32_call(adr_arm32::State& s,uint32_t number) {
    const uint32_t a=s.r[0],b=s.r[1],c=s.r[2],d=s.r[3],e=s.r[4],g=s.r[5];
    const auto s32=[](uint32_t v){return static_cast<int64_t>(static_cast<int32_t>(v));};
    const auto s64=[](uint32_t l,uint32_t h){return static_cast<int64_t>(l|(static_cast<uint64_t>(h)<<32));};  // a 64-bit argument: an even register and the next
    Times32 time;
    switch(number) {
    // ---- files
    case 5:return linux_call(257,-100,a,open_flags_to_x86(b),c);              // open
    case 322:return linux_call(257,s32(a),b,open_flags_to_x86(c),d);         // openat
    case 359:return linux_call(293,a,open_flags_to_x86(b));                  // pipe2
    case 19:return linux_call(8,a,s32(b),c);                                 // lseek
    case 140: {                                                              // _llseek
        const int64_t r=linux_call(8,a,s64(c,b),e);if(r<0)return r;
        if(!d)return -kEFAULT;
        std::memcpy(low<void>(d),&r,8);return 0;
    }
    case 145:case 146:case 361:case 362: {                                   // readv writev preadv pwritev
        if(c>1024)return -kEINVAL;
        std::vector<IoVec> iov;for(uint32_t i=0;i<c;++i){const Iovec32& v=low<const Iovec32>(b)[i];iov.push_back({low<void>(v.base),v.length});}
        const int64_t nr=number==145?19:number==146?20:number==361?295:296;return linux_call(nr,a,iov.data(),iov.size(),number>=361?s64(d,e):0);
    }
    case 180:return linux_call(17,a,b,c,s64(e,g));                           // pread64
    case 181:return linux_call(18,a,b,c,s64(e,g));                           // pwrite64
    case 193:return linux_call(76,a,s64(c,d));                               // truncate64
    case 194:return linux_call(77,a,s64(c,d));                               // ftruncate64
    case 93:return linux_call(77,a,s32(b));                                  // ftruncate
    case 270:return linux_call(221,a,s64(c,d),s64(e,g),b);                   // arm_fadvise64_64
    case 352:return linux_call(285,a,b,s64(c,d),s64(e,g));                   // fallocate
    case 225:return linux_call(187,a,s64(c,d),e);                            // readahead
    case 195:case 196:{LinuxStat x{};return arm32_stat(linux_call(262,-100,a,&x,number==196?0x100:0),x,b);}  // stat64, lstat64
    case 197:{LinuxStat x{};return arm32_stat(linux_call(5,a,&x),x,b);}      // fstat64
    case 327:{LinuxStat x{};return arm32_stat(linux_call(262,s32(a),b,&x,d),x,c);}  // fstatat64
    case 266:case 267: {                                                     // statfs64, fstatfs64 (path or descriptor, size, result)
        LinuxStatfs x{};const int64_t r=linux_call(number==266?137:138,a,&x);if(r)return r;
        if(!c)return -kEFAULT;
        Statfs32 o{};o.type=static_cast<uint32_t>(x.type);o.bsize=static_cast<uint32_t>(x.bsize);o.blocks=x.blocks;o.bfree=x.bfree;o.bavail=x.bavail;o.files=x.files;o.ffree=x.ffree;
        std::memcpy(o.fsid,x.fsid,8);o.namelen=static_cast<uint32_t>(x.namelen);o.frsize=static_cast<uint32_t>(x.frsize);o.flags=static_cast<uint32_t>(x.flags);
        std::memcpy(low<void>(c),&o,sizeof o);return 0;
    }
    case 55:case 221: {                                                      // fcntl, fcntl64
        if(b>=12 && b<=14)return linux_call(72,a,b-7,c);                     // F_GETLK64 F_SETLK64 F_SETLKW64: the layout is the same
        if(b>=36 && b<=38)return linux_call(72,a,b,c);                       // F_OFD_*: always the 64-bit layout
        if(b>=5 && b<=7) {
            auto* user=low<Flock32>(c);if(!user)return -kEFAULT;
            LinuxFlock l{};l.type=user->type;l.whence=user->whence;l.start=user->start;l.len=user->len;l.pid=user->pid;
            const int64_t r=linux_call(72,a,b,&l);
            if(!r && b==5)*user={l.type,l.whence,static_cast<int32_t>(l.start),static_cast<int32_t>(l.len),l.pid};
            return r;
        }
        const int64_t r=linux_call(72,a,b,b==4?open_flags_to_x86(c):s32(c));
        return b==3 && r>=0?open_flags_to_arm64(r):r;
    }
    // ---- memory
    case 192:return arm32_map(a,b,c,d,s32(e),static_cast<uint64_t>(g)<<12);  // mmap2
    case 125: {                                                              // mprotect
        const int64_t r=linux_call(10,a,b,c&3);
        if(!r){const uint64_t end=a+round_up(b,kPage);if(c&4)adr_arm64::add_code(a,end);else adr_arm64::remove_code(a,end);}
        return r;
    }
    case 91:case 163: {                                                      // munmap, mremap
        const uint64_t end=a+round_up(b,kPage);const bool code=number==163 && adr_arm64::is_code(a);
        adr_arm64::remove_code(a,end);
        t_guest_sp=1;const int64_t r=number==91?linux_call(11,a,b):linux_call(25,a,b,c,d,e);t_guest_sp=0;
        if(code && (r>=0 || r<-4095))adr_arm64::add_code(static_cast<uint64_t>(r),static_cast<uint64_t>(r)+round_up(c,kPage));
        return r;
    }
    // ---- waiting
    case 240: {                                                              // futex: a time, or a number for the requeue and wake-op calls
        const uint32_t cmd=b&0x7f;const bool timed=cmd==0 || cmd==9 || cmd==6 || cmd==11 || cmd==13;
        return timed?linux_call(202,a,b,c,time.get(d),e,g):linux_call(202,a,b,c,d,e,g);
    }
    case 142: {                                                              // _newselect: a struct timeval, written back as on Linux
        if(!e)return linux_call(23,a,b,c,d,0);
        auto* user=low<Timespec32>(e);LinuxTimeval tv{user->sec,user->nsec};
        const int64_t r=linux_call(23,a,b,c,d,&tv);*user={static_cast<int32_t>(tv.sec),static_cast<int32_t>(tv.usec)};return r;
    }
    case 335:case 413: {                                                     // pselect6: the last argument is {const sigset_t*, size_t}
        uint64_t set[2]{};if(g){const auto* user=low<const uint32_t>(g);set[0]=user[0];set[1]=user[1];}
        return linux_call(270,a,b,c,d,number==413?low<const LinuxTimespec>(e):time.get(e),g?set:nullptr);
    }
    case 336:return linux_call(271,a,b,time.get(c),d,e);                     // ppoll
    case 251: {                                                              // epoll_ctl
        LinuxEpollEvent x{};const auto* in=low<const Arm64EpollEvent>(d);if(in){x.events=in->events;x.data=in->data;}
        return linux_call(233,a,b,c,in?&x:nullptr);
    }
    case 252:case 346:case 441: {                                            // epoll_wait, epoll_pwait, epoll_pwait2
        const int64_t room=s32(c);if(room<=0 || !b)return room<=0?-kEINVAL:-kEFAULT;
        std::vector<LinuxEpollEvent> events(static_cast<size_t>(std::min<int64_t>(room,1024)));
        const int64_t n=number==252?linux_call(232,a,events.data(),events.size(),d):linux_call(number==346?281:441,a,events.data(),events.size(),d,e,g);
        for(int64_t i=0;i<n;++i)low<Arm64EpollEvent>(b)[i]={events[static_cast<size_t>(i)].events,0,events[static_cast<size_t>(i)].data};
        return n;
    }
    // ---- time
    case 263:case 264: {                                                     // clock_gettime, clock_getres
        LinuxTimespec t{};const int64_t r=linux_call(number==263?228:229,s32(a),&t);if(r)return r;
        if(!b)return number==263?-kEFAULT:0;
        *low<Timespec32>(b)=narrow(t);return 0;
    }
    case 162:case 265: {                                                     // nanosleep, clock_nanosleep
        const uint32_t want=number==162?a:c,left=number==162?b:d;if(!want)return -kEFAULT;
        LinuxTimespec rest{};const LinuxTimespec* in=time.get(want);
        try {return number==162?linux_call(35,in,left?&rest:nullptr):linux_call(230,s32(a),b,in,left?&rest:nullptr);}
        catch(const Interrupted&) {if(left && !(number==265 && (b&1)))*low<Timespec32>(left)=narrow(rest);throw;}
    }
    case 78: {                                                               // gettimeofday
        LinuxTimeval t{};const int64_t r=linux_call(96,&t,b);if(!r && a)*low<Timespec32>(a)={static_cast<int32_t>(t.sec),static_cast<int32_t>(t.usec)};return r;
    }
    case 348:return linux_call(280,s32(a),b,time.get(c,2),d);                // utimensat
    case 258:case 353: {                                                     // timer_settime, timerfd_settime
        LinuxItimerspec in{},old{};if(!c)return -kEFAULT;
        const auto* user=low<const Itimerspec32>(c);in={wide(user->interval),wide(user->value)};
        const int64_t r=linux_call(number==258?223:286,a,b,&in,d?&old:nullptr);
        if(!r && d)*low<Itimerspec32>(d)={narrow(old.interval),narrow(old.value)};
        return r;
    }
    case 259:case 354: {                                                     // timer_gettime, timerfd_gettime
        LinuxItimerspec now{};const int64_t r=linux_call(number==259?224:287,a,&now);
        if(!r && b)*low<Itimerspec32>(b)={narrow(now.interval),narrow(now.value)};
        return r;
    }
    case 257: {                                                              // timer_create
        if(!b)return linux_call(222,s32(a),0,c);
        const auto* user=low<const Sigevent32>(b);LinuxSigevent event{};event.value=user->value;event.signo=user->signo;event.notify=user->notify;event.tid=user->tid;
        return linux_call(222,s32(a),&event,c);
    }
    // ---- sockets
    case 289:return linux_call(44,a,b,c,d,0,0);                              // send
    case 291:return linux_call(45,a,b,c,d,0,0);                              // recv
    case 296:case 297: {                                                     // sendmsg, recvmsg
        auto* user=low<Msghdr32>(b);if(!user)return -kEFAULT;
        Message32 m;if(const int64_t r=m.from(*user,number==296))return r;
        const int64_t r=linux_call(number==296?46:47,a,&m.m,c);if(number==297 && r>=0)m.back(*user);
        return r;
    }
    case 374:case 365:case 417: {                                            // sendmmsg, recvmmsg
        const bool send=number==374;auto* user=low<Mmsghdr32>(b);if(!user)return -kEFAULT;
        const uint32_t count=std::min<uint32_t>(c,1024);std::vector<Message32> all(count);std::vector<LinuxMmsghdr> v(count);
        for(uint32_t i=0;i<count;++i){if(const int64_t r=all[i].from(user[i].hdr,send))return r;v[i].hdr=all[i].m;}
        const int64_t n=linux_call(send?307:299,a,v.data(),count,d,send?nullptr:number==417?low<const LinuxTimespec>(e):time.get(e));
        for(int64_t i=0;i<n;++i){const auto k=static_cast<size_t>(i);if(!send){all[k].m=v[k].hdr;all[k].back(user[k].hdr);}user[k].len=v[k].len;}
        return n;
    }
    case 294:case 295: {                                                     // setsockopt, getsockopt: SO_RCVTIMEO and SO_SNDTIMEO have a time in them
        const bool set=number==294;
        if(b!=1 || (c!=20 && c!=21 && c!=66 && c!=67))return linux_call(set?54:55,a,b,c,d,e);
        const bool wide_time=c>=66;const uint32_t name=wide_time?c-46:c;
        if(wide_time)return linux_call(set?54:55,a,b,name,d,e);
        LinuxTimeval tv{};auto* user=low<Timespec32>(d);
        if(set){if(e<sizeof *user)return -kEINVAL;if(!user)return -kEFAULT;tv={user->sec,user->nsec};return linux_call(54,a,b,name,&tv,sizeof tv);}
        uint32_t length=sizeof tv;const int64_t r=linux_call(55,a,b,name,&tv,&length);if(r)return r;
        if(!user || !e)return -kEFAULT;
        const Timespec32 out{static_cast<int32_t>(tv.sec),static_cast<int32_t>(tv.usec)};auto* size=low<uint32_t>(e);
        *size=std::min<uint32_t>(*size,sizeof out);std::memcpy(user,&out,*size);return 0;
    }
    // ---- signals
    case 174: {                                                              // rt_sigaction
        KernelSigaction in{},old{};const auto* user=low<const Sigaction32>(b);
        if(user)in={user->handler,user->flags,user->restorer,join(user->mask)};
        const int64_t r=linux_call(13,s32(a),user?&in:nullptr,c?&old:nullptr,d);
        if(!r && c)*low<Sigaction32>(c)={static_cast<uint32_t>(old.handler),static_cast<uint32_t>(old.flags),static_cast<uint32_t>(old.restorer),{static_cast<uint32_t>(old.mask),static_cast<uint32_t>(old.mask>>32)}};
        return r;
    }
    case 177:case 421: {                                                     // rt_sigtimedwait
        LinuxSiginfo info{};const int64_t r=linux_call(128,a,&info,number==421?low<const LinuxTimespec>(c):time.get(c),d);
        if(r>=0 && b)siginfo_to_arm32(info,*low<Siginfo32>(b));
        return r;
    }
    case 178:case 363: {                                                     // rt_sigqueueinfo, rt_tgsigqueueinfo
        const uint32_t from=number==178?c:d;if(!from)return -kEFAULT;
        const auto* user=low<const Siginfo32>(from);LinuxSiginfo info{};info.signo=user->signo;info.error=user->error;info.code=user->code;std::memcpy(info.u.raw,user->fields,12);
        return number==178?linux_call(129,a,b,&info):linux_call(297,a,b,c,&info);
    }
    case 186: {                                                              // sigaltstack
        LinuxStackT in{},old{};const auto* user=low<const StackT32>(a);if(user){in.sp=user->sp;in.flags=user->flags;in.size=user->size;}
        t_guest_sp=s.r[13];const int64_t r=linux_call(131,user?&in:nullptr,b?&old:nullptr);t_guest_sp=0;
        if(!r && b)*low<StackT32>(b)={static_cast<uint32_t>(old.sp),old.flags,static_cast<uint32_t>(old.size)};
        return r;
    }
    // ---- the process
    case 1:                                                                  // exit: the thread ends
        if(t_record){t_record->exit_status=static_cast<int>(a);end_thread();finish_child(t_record);}
        return linux_call(60,a);
    case 122:{const int64_t r=linux_call(63,a);if(!r)std::strcpy(low<LinuxUtsname>(a)->machine,"armv8l");return r;}  // uname, as a 32-bit process of a 64-bit kernel sees it
    case 172:                                                                // prctl: no tagged addresses
        if(a==55 || a==56)return -kEINVAL;
        return linux_call(157,s32(a),b,c,d,e);
    case 191:case 76: {                                                      // ugetrlimit, getrlimit
        LinuxRlimit x{};const int64_t r=linux_call(97,a,&x);if(r)return r;
        if(!b || !app_writes(low<uint32_t>(b),8))return -kEFAULT;
        const auto cut=[](uint64_t v){return static_cast<uint32_t>(std::min<uint64_t>(v,0xffffffffu));};auto* user=low<uint32_t>(b);user[0]=cut(x.cur);user[1]=cut(x.max);return 0;
    }
    case 75: {                                                               // setrlimit
        const auto* user=low<const uint32_t>(b);if(!user)return -kEFAULT;
        const auto grow=[](uint32_t v){return v==0xffffffffu?~uint64_t{0}:v;};const LinuxRlimit x{grow(user[0]),grow(user[1])};return linux_call(160,a,&x);
    }
    case 77: {                                                               // getrusage
        LinuxRusage x{};const int64_t r=linux_call(98,s32(a),&x);if(r)return r;
        if(!b)return -kEFAULT;
        auto* user=low<int32_t>(b);user[0]=static_cast<int32_t>(x.utime.sec);user[1]=static_cast<int32_t>(x.utime.usec);user[2]=static_cast<int32_t>(x.stime.sec);user[3]=static_cast<int32_t>(x.stime.usec);
        for(int i=0;i<14;++i)user[4+i]=static_cast<int32_t>(x.rest[i]);
        return 0;
    }
    case 116: {                                                              // sysinfo: in larger units when a number would not fit
        LinuxSysinfo x{};const int64_t r=linux_call(99,&x);if(r)return r;
        if(!a)return -kEFAULT;
        uint64_t unit=x.mem_unit?x.mem_unit:1;int shift=0;while(unit<kPage && ((x.totalram|x.totalswap)>>shift)>0xffffffffu){unit*=2;++shift;}
        Sysinfo32 o{};o.uptime=static_cast<int32_t>(x.uptime);for(int i=0;i<3;++i)o.loads[i]=static_cast<uint32_t>(x.loads[i]);
        o.totalram=static_cast<uint32_t>(x.totalram>>shift);o.freeram=static_cast<uint32_t>(x.freeram>>shift);o.sharedram=static_cast<uint32_t>(x.sharedram>>shift);o.bufferram=static_cast<uint32_t>(x.bufferram>>shift);
        o.totalswap=static_cast<uint32_t>(x.totalswap>>shift);o.freeswap=static_cast<uint32_t>(x.freeswap>>shift);o.procs=x.procs;o.mem_unit=static_cast<uint32_t>(unit);
        *low<Sysinfo32>(a)=o;return 0;
    }
    default: {
        const int64_t nr=arm32_number(number);if(nr<0)return -kENOSYS;
        return linux_call(nr,a,b,c,d,e,g);
    }
    }
}
void arm32_system_call(adr_arm32::State& s) {
    static const bool trace=[]{wchar_t v[4]{};return GetEnvironmentVariableW(L"ANDRODOS_BIONIC_TRACE",v,4)==1 && v[0]==L'1';}();
    const uint32_t number=s.r[7],size=(s.cpsr&kArm32Thumb)?2:4;
    switch(number) {
    case 119:arm32_sigreturn(s,false);arm32_deliver_pending(s);return;
    case 173:arm32_sigreturn(s,true);arm32_deliver_pending(s);return;
    case 0xf0001:s.r[15]-=size;arm32_stopped(s,AndroDosArmStop{ADR_ARM_STOP_BREAKPOINT,0,s.r[15],0,0});return;
    case 0xf0002:adr_arm64::invalidate(s.r[0],s.r[1]>s.r[0]?s.r[1]-s.r[0]:0);s.r[0]=0;return;                    // cacheflush(start, end, flags)
    case 0xf0005:s.tpidruro=s.r[0];set_thread_pointer(low<void>(s.r[0]));s.r[0]=0;return;                          // set_tls
    default:break;
    }
    const uint32_t first=s.r[0];const int64_t nr=arm32_number(number);int64_t result;
    if(number==120)result=arm32_clone(s);
    else {
        self_target();
        try {InterruptibleScope scope;result=arm32_call(s,number);}
        catch(const Interrupted&) {
            // The svc again, after the handler: its frame gets this state.
            if(!signal_waiting() || starts_again(nr)){s.r[15]-=size;s.r[0]=first;arm32_deliver_pending(s);return;}
            result=-kEINTR;
        } catch(...) {result=-kENOMEM;}
        if(result==-kENOSYS && nr<0)logf("ANDRODOS_BIONIC_UNIMPLEMENTED arm system call %u",number);
        if(trace)std::fprintf(stderr,"ANDRODOS_BIONIC_TRACE tid=%lu arm %u %s(0x%x, 0x%x, 0x%x, 0x%x) = %lld\n",GetCurrentThreadId(),number,syscall_name(nr),first,s.r[1],s.r[2],s.r[3],static_cast<long long>(result));
    }
    if(result>0xffffffffLL)die("arm system call %u gave the address 0x%llx, which 32-bit code cannot use",number,static_cast<unsigned long long>(result));
    s.r[0]=static_cast<uint32_t>(result);
    arm32_deliver_pending(s);
}
void arm32_fatal(const char* message){die("%s",message);}
// ---- the glue's host table (androdos_ld.cpp, struct AndroDosBionicHost as 32-bit code lays it out)
struct Host32 {
    uint32_t version,size,map,set_thread_pointer,gettid,getpid,log,fatal,dlopen,dlsym,dlclose,dlerror,dladdr,dl_iterate_phdr,dlopen_ext;
    uint32_t progname,environment,random16,uid,gid;int32_t target_sdk_version;uint32_t find_exidx;
};
struct DlextInfo32 {uint32_t flags_low,flags_high,reserved_addr,reserved_size;int32_t relro_fd,library_fd;int64_t library_fd_offset;uint32_t library_namespace;};
struct DlInfo32 {uint32_t fname,fbase,sname,saddr;};
struct DlPhdrInfo64 {uint64_t addr;const char* name;const void* phdr;uint16_t phnum;uint64_t adds,subs;size_t tls_modid;void* tls_data;};
struct DlPhdrInfo32 {uint32_t addr,name,phdr;uint16_t phnum,pad;uint64_t adds,subs;uint32_t tls_modid,tls_data;};
static_assert(sizeof(DlPhdrInfo32)==40,"struct dl_phdr_info (32-bit)");
// 32-bit Android numbers these its own way: RTLD_DEFAULT and RTLD_NEXT are -1 and -2, RTLD_GLOBAL is 2 and RTLD_NOW 0.
void* dl_handle32(uint32_t handle){return handle==0xffffffffu?nullptr:handle==0xfffffffeu?reinterpret_cast<void*>(-1L):adr_arm32::object_of(handle);}
int dl_flags32(uint32_t flags){return static_cast<int>((flags&~3u)|((flags&1)?1:2)|((flags&2)?0x100:0));}
struct PhdrWalk {uint32_t callback,data;};
SYSV int phdr_walk32(const DlPhdrInfo64* info,size_t,void* raw) {
    const auto* walk=static_cast<const PhdrWalk*>(raw);adr_arm32::State& s=adr_arm32::state();
    // On the guest's stack, below what it uses.
    const uint32_t sp=s.r[13],at=(sp-static_cast<uint32_t>(sizeof(DlPhdrInfo32))-64)&~7u;
    *low<DlPhdrInfo32>(at)={static_cast<uint32_t>(info->addr),adr_arm32::guest_string(info->name),static_cast<uint32_t>(reinterpret_cast<uint64_t>(info->phdr)),info->phnum,0,info->adds,info->subs,
        static_cast<uint32_t>(info->tls_modid),static_cast<uint32_t>(reinterpret_cast<uint64_t>(info->tls_data))};
    s.r[13]=at;const auto r=static_cast<int>(adr_arm32::call(walk->callback,at,sizeof(DlPhdrInfo32),walk->data));s.r[13]=sp;
    return r;
}
uint32_t arm32_host() {
    using adr_arm32::State;using adr_arm32::Arguments;using adr_arm32::guest_function;using adr_arm32::host_function;using adr_arm32::set_result;
    auto* host=static_cast<Host32*>(adr_arm32::low_reserve(kPage,MEM_COMMIT,PAGE_READWRITE));if(!host)die("no memory below 4 GB for the loader glue");
    const auto address=[](auto* function){return reinterpret_cast<const void*>(function);};
    host->version=2;host->size=sizeof(Host32);
    host->map=host_function(address(&host_map),"pu");host->set_thread_pointer=host_function(address(&host_set_tp),"vp");
    host->gettid=host_function(address(&host_gettid),"i");host->getpid=host_function(address(&host_getpid),"i");
    host->log=host_function(address(&host_log),"vp");host->fatal=host_function(address(&host_fatal),"vp");
    host->dlopen=guest_function([](State& s,uint64_t){Arguments a(s);const char* name=a.pointer<const char>();const uint32_t flags=a.word();
        set_result(s,adr_arm32::handle_of(g_hooks.dlopen(name,dl_flags32(flags),a.pointer<void>())));},0);
    host->dlsym=guest_function([](State& s,uint64_t){Arguments a(s);void* handle=dl_handle32(a.word());const char* symbol=a.pointer<const char>();const char* version=a.pointer<const char>();
        set_result(s,static_cast<uint32_t>(reinterpret_cast<uint64_t>(g_hooks.dlsym(handle,symbol,version,a.pointer<void>()))));},0);
    host->dlclose=guest_function([](State& s,uint64_t){set_result(s,static_cast<uint32_t>(g_hooks.dlclose(dl_handle32(s.r[0]))));},0);
    host->dlerror=host_function(address(g_hooks.dlerror),"t");
    host->dladdr=guest_function([](State& s,uint64_t){Arguments a(s);const void* at=a.pointer<void>();auto* out=a.pointer<DlInfo32>();
        struct {const char* fname;void* fbase;const char* sname;void* saddr;} info{};const int r=g_hooks.dladdr(at,&info);
        if(r && out)*out={adr_arm32::guest_string(info.fname),static_cast<uint32_t>(reinterpret_cast<uint64_t>(info.fbase)),adr_arm32::guest_string(info.sname),static_cast<uint32_t>(reinterpret_cast<uint64_t>(info.saddr))};
        set_result(s,static_cast<uint32_t>(r));},0);
    host->dl_iterate_phdr=guest_function([](State& s,uint64_t){PhdrWalk walk{s.r[0],s.r[1]};
        set_result(s,static_cast<uint32_t>(g_hooks.dl_iterate_phdr(reinterpret_cast<void*>(&phdr_walk32),&walk)));},0);
    host->dlopen_ext=guest_function([](State& s,uint64_t){Arguments a(s);const char* name=a.pointer<const char>();const uint32_t flags=a.word();const auto* in=a.pointer<const DlextInfo32>();
        const DlextInfo info{in->flags_low|(static_cast<uint64_t>(in->flags_high)<<32),low<void>(in->reserved_addr),in->reserved_size,in->relro_fd,in->library_fd,in->library_fd_offset,low<void>(in->library_namespace)};
        set_result(s,adr_arm32::handle_of(g_hooks.dlopen_ext(name,dl_flags32(flags),&info,a.pointer<void>())));},0);
    host->find_exidx=guest_function([](State& s,uint64_t){set_result(s,g_hooks.find_exidx?g_hooks.find_exidx(s.r[0],low<int32_t>(s.r[1])):0);},0);
    host->progname=adr_arm32::guest_string("/system/bin/app_process32");
    size_t count=0;char** environment=AndroDosArtVmGuestEnviron();while(environment && environment[count])++count;
    auto* list=static_cast<uint32_t*>(adr_arm32::low_reserve(round_up((count+1)*4,kPage),MEM_COMMIT,PAGE_READWRITE));if(!list)die("no memory below 4 GB for the environment");
    for(size_t i=0;i<count;++i)list[i]=adr_arm32::guest_string(environment[i]);
    host->environment=static_cast<uint32_t>(reinterpret_cast<uint64_t>(list));
    auto* random=reinterpret_cast<uint8_t*>(host+1);std::memcpy(random,g_random16,sizeof g_random16);host->random16=static_cast<uint32_t>(reinterpret_cast<uint64_t>(random));
    host->uid=host->gid=kAppUid;host->target_sdk_version=35;
    return static_cast<uint32_t>(reinterpret_cast<uint64_t>(host));
}
