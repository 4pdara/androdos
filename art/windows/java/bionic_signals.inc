// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// ---- signals to another thread (part of bionic_runtime.cpp, inside its unnamed namespace)
// pthread_kill to a thread with a handler, as the garbage collector of Unity and Mono uses it: it
// stops every other thread with a signal whose handler waits in sigsuspend for a second one, and
// reads their stacks. Linux interrupts the thread wherever it is. Here the sender leaves the signal
// with the thread (SignalTarget::sent) and makes it look:
//  - waiting in a system call: the wait ends (a futex as woken, the others with -EINTR or, with
//    SA_RESTART, from the start), and the handler runs as the call returns;
//  - running ARM code: the translator stops it between two blocks (adr_arm64::interrupt, adr_arm32::interrupt);
//  - running x86_64 code of the app: the thread is suspended and continued in the handler, on a
//    signal frame that has every register (redirect);
//  - in host code (Java, a driver, a function of the engine): nothing happens until it comes back.
//    A thread that waits there without end does not take the signal, and who waits for its answer
//    waits too. That is the one difference from Linux.
struct SignalTarget {
    DWORD tid=0;HANDLE thread=nullptr,wake=nullptr;
    std::atomic<uint64_t> sent{0};std::atomic<int32_t> code[65]{};
    std::atomic<uint32_t*> futex{nullptr};
    // The thread's own variables: read or written by others only with `lock` held and not `ended`.
    std::mutex lock;bool ended=false;
    uint64_t* mask=nullptr;LinuxStackT* altstack=nullptr;PendingFault* fault=nullptr;adr_arm64::State* guest=nullptr;adr_arm32::State* guest32=nullptr;
    ~SignalTarget(){if(thread)CloseHandle(thread);if(wake)CloseHandle(wake);}
};
std::mutex g_targets_lock;std::map<DWORD,std::shared_ptr<SignalTarget>>& g_targets=*new std::map<DWORD,std::shared_ptr<SignalTarget>>;
thread_local SignalTarget* t_target=nullptr;thread_local bool t_target_ended=false;
DWORD target_slot();
void end_target(SignalTarget* t) {
    t_target=nullptr;t_target_ended=true;if(!t)return;
    if(target_slot()!=FLS_OUT_OF_INDEXES)FlsSetValue(target_slot(),nullptr);
    {std::lock_guard<std::mutex> guard(t->lock);t->ended=true;}
    std::lock_guard<std::mutex> guard(g_targets_lock);
    const auto it=g_targets.find(t->tid);if(it!=g_targets.end() && it->second.get()==t)g_targets.erase(it);
}
// By the FLS slot: at the thread's end its thread_locals may be gone already (emulated TLS).
void end_target(){end_target(target_slot()==FLS_OUT_OF_INDEXES?t_target:static_cast<SignalTarget*>(FlsGetValue(target_slot())));}
void WINAPI target_thread_exit(void* raw){if(raw)end_target(static_cast<SignalTarget*>(raw));}
DWORD target_slot(){static const DWORD slot=FlsAlloc(&target_thread_exit);return slot;}
// The calling thread, known to senders from its first system call on, and Java's threads from their first native call on.
SignalTarget* self_target() {
    if(t_target || t_target_ended)return t_target;
    const DWORD exit_slot=target_slot();
    auto t=std::make_shared<SignalTarget>();t->tid=GetCurrentThreadId();
    t->thread=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_SET_CONTEXT|THREAD_QUERY_LIMITED_INFORMATION,FALSE,t->tid);
    t->wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    t->mask=&t_sigmask;t->altstack=&t_altstack;t->fault=&t_fault;if(adr_arm64::active())t->guest=&adr_arm64::state();if(adr_arm32::active())t->guest32=&adr_arm32::state();
    if(exit_slot!=FLS_OUT_OF_INDEXES)FlsSetValue(exit_slot,t.get());
    t_target=t.get();
    std::lock_guard<std::mutex> guard(g_targets_lock);g_targets[t->tid]=t;return t_target;
}
// ---- the thread's own side
void take_sent() {
    if(!t_target)return;
    for(uint64_t got=t_target->sent.exchange(0);got;got&=got-1) {
        const int sig=__builtin_ctzll(got)+1;
        t_pending|=sigbit(sig);t_from_other|=sigbit(sig);t_pending_code[sig]=t_target->code[sig];t_pending_pid[sig]=static_cast<int32_t>(GetCurrentProcessId());
    }
}
bool signal_waiting() {
    take_sent();
    for(uint64_t ready=t_pending&~t_sigmask;ready;ready&=ready-1) {
        const int64_t sig=__builtin_ctzll(ready)+1;const KernelSigaction a=action_of(sig);
        if(a.handler==1 || (a.handler==0 && default_ignored(sig)))t_pending&=~sigbit(sig);else return true;
    }
    return false;
}
// Whether the system call that a signal ended begins again after the handler: signal(7)'s list, and
// SA_RESTART of the signal that comes first. Polls, sleeps and the waits for signals never do.
bool starts_again(int64_t nr) {
    switch(nr) {
    case 0:case 1:case 2:case 16:case 17:case 18:case 19:case 20:case 43:case 44:case 45:case 46:case 47:case 61:case 72:case 73:case 257:case 288:case 295:case 296:break;
    default:return false;
    }
    const uint64_t ready=t_pending&~t_sigmask;
    return ready && (action_of(__builtin_ctzll(ready)+1).flags&0x10000000);
}
FutexScope::FutexScope(uint32_t* address){if(t_target)t_target->futex=address;}
FutexScope::~FutexScope(){if(t_target)t_target->futex=nullptr;}
// nanosleep: leaves with Interrupted, and the time that was left.
void sleep_app(int64_t ns,LinuxTimespec* left) {
    const int64_t end=to_ns(monotonic())+ns;
    HANDLE timer=ns>0 && t_target && t_target->wake?CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS):nullptr;
    LARGE_INTEGER due;due.QuadPart=-((ns+99)/100);
    if(!timer || !SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))sleep_ns(ns);
    else for(;;) {
        if(signal_waiting()) {
            CloseHandle(timer);const int64_t rest=std::max<int64_t>(end-to_ns(monotonic()),0);
            if(left)*left={rest/1000000000,rest%1000000000};
            throw Interrupted{};
        }
        const HANDLE both[]={timer,t_target->wake};
        if(WaitForMultipleObjects(2,both,FALSE,INFINITE)!=WAIT_OBJECT_0+1)break;
    }
    if(timer)CloseHandle(timer);
    if(left)*left={0,0};
}
// ---- the sender's side
// A CONTEXT with room for the upper halves of the ymm registers, made before anything is suspended:
// the stopped thread may hold the heap's lock.
struct WideContext {
    std::vector<uint8_t> memory;CONTEXT* context=nullptr;bool avx=false;
    WideContext() {
        const bool has=GetEnabledXStateFeatures()&(1ull<<2);const DWORD flags=CONTEXT_CONTROL|CONTEXT_INTEGER|CONTEXT_FLOATING_POINT|(has?0x100040:0);  // CONTEXT_XSTATE
        DWORD size=0;InitializeContext(nullptr,flags,nullptr,&size);memory.resize(size+64);
        if(!InitializeContext(memory.data(),flags,&context,&size)){context=nullptr;return;}
        avx=has && SetXStateFeaturesMask(context,1ull<<2);
    }
};
// The first signal the thread would take now, with its handler; 0: none.
int64_t next_sent(SignalTarget& t,KernelSigaction& a) {
    for(uint64_t ready=t.sent&~__atomic_load_n(t.mask,__ATOMIC_RELAXED);ready;ready&=ready-1) {
        const int64_t sig=__builtin_ctzll(ready)+1;a=action_of(sig);
        if(a.handler>1)return sig;
        t.sent&=~sigbit(sig);
    }
    return 0;
}
// With t.lock held: a thread in the app's x86_64 code continues in the handler. As deliver_fault,
// but the place is any instruction, so the red zone and the upper vector halves stay as they are.
void redirect(SignalTarget& t) {
    static thread_local WideContext wide;
    KernelSigaction a{};const int64_t sig=next_sent(t,a);
    if(!sig || !wide.context || !t.thread || SuspendThread(t.thread)==static_cast<DWORD>(-1))return;
    // From here to ResumeThread: no allocation, no lock, no log.
    CONTEXT& c=*wide.context;
    if(wide.avx)SetXStateFeaturesMask(&c,1ull<<2);
    if(GetThreadContext(t.thread,&c) && in_code(c.Rip) && !(*t.mask&sigbit(sig)) && (t.sent.fetch_and(~sigbit(sig))&sigbit(sig))) {
        const LinuxStackT& alt=*t.altstack;
        const bool on_alt=!(alt.flags&kSS_DISABLE) && c.Rsp>alt.sp && c.Rsp<=alt.sp+alt.size;
        const bool altstack=(a.flags&kSA_ONSTACK) && !(alt.flags&kSS_DISABLE) && !on_alt;
        const uint64_t top=altstack?alt.sp+alt.size:c.Rsp-128;
        const uint64_t fp=(top-kXstateSize-64)&~63ULL,frame=((fp-sizeof(LinuxSiginfo)-sizeof(LinuxUcontext)-8)&~15ULL)-8;
        PendingFault& p=*t.fault;
        std::memcpy(&p.context,&c,sizeof(CONTEXT));p.signal={};p.signal.sig=static_cast<int>(sig);p.signal.code=t.code[sig];p.signal.sent=true;
        p.action=a;p.altstack=altstack;p.frame=frame;p.fp=fp;
        if(wide.avx) {
            auto* header=reinterpret_cast<uint64_t*>(fp+512);std::memset(header,0,64+256);
            DWORD64 used=0;DWORD length=0;const void* upper=GetXStateFeaturesMask(&c,&used)?LocateXStateFeature(&c,2,&length):nullptr;
            if((used&(1ull<<2)) && upper && length>=256){header[0]=1ull<<2;std::memcpy(header+8,upper,256);}
            p.signal.avx=true;  // unused halves are zero, and are zero again after the handler
        }
        CONTEXT to;std::memcpy(&to,&c,sizeof to);to.ContextFlags=CONTEXT_CONTROL;
        to.Rsp=frame-72;to.Rip=reinterpret_cast<uint64_t>(&adr_bionic_signal_trampoline);to.EFlags&=~0x400u;
        if(!SetThreadContext(t.thread,&to))t.sent|=sigbit(sig);
    }
    ResumeThread(t.thread);
}
// True while the signal is still on its way.
bool nudge(SignalTarget& t) {
    std::lock_guard<std::mutex> guard(t.lock);KernelSigaction a{};
    if(t.ended || !next_sent(t,a))return false;
    if(uint32_t* address=t.futex)WakeByAddressAll(address);
    if(!t.guest)redirect(t);
    return true;
}
// Threads that did not take a signal at once: they were just about to wait, or are in host code.
std::mutex g_late_lock;std::condition_variable& g_late_cv=*new std::condition_variable;
std::vector<std::shared_ptr<SignalTarget>>& g_late=*new std::vector<std::shared_ptr<SignalTarget>>;
void late_signals() {
    std::vector<std::shared_ptr<SignalTarget>> now;int turns=0;
    for(;;) {
        {
            std::unique_lock<std::mutex> lock(g_late_lock);
            if(now.empty()){turns=0;g_late_cv.wait(lock,[]{return !g_late.empty();});}
            if(!g_late.empty()){turns=0;for(auto& t:g_late)if(std::find(now.begin(),now.end(),t)==now.end())now.push_back(t);g_late.clear();}
        }
        now.erase(std::remove_if(now.begin(),now.end(),[](const std::shared_ptr<SignalTarget>& t){return !nudge(*t);}),now.end());
        if(!now.empty())sleep_ns(++turns<400?250000:10000000);
    }
}
bool send_to_thread(DWORD tid,int64_t sig,int32_t code) {
    std::shared_ptr<SignalTarget> t;
    {std::lock_guard<std::mutex> guard(g_targets_lock);const auto it=g_targets.find(tid);if(it==g_targets.end())return false;t=it->second;}
    g_cross_signals=true;
    t->code[sig]=code;t->sent|=sigbit(sig);
    {std::lock_guard<std::mutex> guard(t->lock);if(!t->ended && t->guest)adr_arm64::interrupt(t->guest);if(!t->ended && t->guest32)adr_arm32::interrupt(t->guest32);}
    if(t->wake)SetEvent(t->wake);
    notify_ready();
    if(!nudge(*t))return true;
    static const bool started=[]{std::thread(late_signals).detach();return true;}();(void)started;
    {std::lock_guard<std::mutex> guard(g_late_lock);g_late.push_back(t);}
    g_late_cv.notify_one();return true;
}
