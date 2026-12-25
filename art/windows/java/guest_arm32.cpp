// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See guest_arm32.hpp.
#include "guest_arm32.hpp"
#include "guest_arm64.hpp"
#include "bionic_runtime.hpp"
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" void adr_arm64_call_host(uint64_t function,AndroDosArmState* s,uint64_t stack_words);
extern "C" void adr_arm32_entry();
// A System V call of the guest function that r11 describes. Frame: rdi rsi rdx rcx r8 r9, xmm0-7.
asm(R"(
    .text
    .globl adr_arm32_entry
    .p2align 4
adr_arm32_entry:
    pushq %rbp
    movq %rsp, %rbp
    subq $176, %rsp
    movq %rdi, 0(%rsp)
    movq %rsi, 8(%rsp)
    movq %rdx, 16(%rsp)
    movq %rcx, 24(%rsp)
    movq %r8, 32(%rsp)
    movq %r9, 40(%rsp)
    movdqa %xmm0, 48(%rsp)
    movdqa %xmm1, 64(%rsp)
    movdqa %xmm2, 80(%rsp)
    movdqa %xmm3, 96(%rsp)
    movdqa %xmm4, 112(%rsp)
    movdqa %xmm5, 128(%rsp)
    movdqa %xmm6, 144(%rsp)
    movdqa %xmm7, 160(%rsp)
    movq %rsp, %rcx
    movq %r11, %rdx
    leaq 16(%rbp), %r8
    subq $32, %rsp
    callq adr_arm32_enter
    addq $32, %rsp
    movq 0(%rsp), %rax
    movdqa 48(%rsp), %xmm0
    leave
    ret
)");

namespace adr_arm32 {
namespace {
constexpr size_t kPage=4096,kGranularity=65536,kThreadStack=1u<<20,kFirstStack=8u<<20,kStackSlack=512;
constexpr uint32_t kThumb=1u<<5,kUserMode=0x10;
std::atomic<const AndroDosArmApi*> g_api{nullptr};
Kernel g_kernel{};
References g_references{};
[[noreturn]] void die(const char* message){if(g_kernel.fatal)g_kernel.fatal(message);std::fprintf(stderr,"%s\n",message);std::fflush(stderr);TerminateProcess(GetCurrentProcess(),134);for(;;)Sleep(INFINITE);}
template <class T> T* at(uint32_t address){return reinterpret_cast<T*>(static_cast<uintptr_t>(address));}
uint32_t low32(const void* p){return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));}

// ---- host entry points: words that the translator stops at (what lies there is never executed)
struct HandlerEntry {Handler handler;uint64_t data;};
constexpr size_t kEntryBytes=1u<<18,kMaxEntries=kEntryBytes/4;
uint32_t g_entries=0;std::mutex g_entry_lock;std::vector<HandlerEntry>& g_handlers=*new std::vector<HandlerEntry>;
std::atomic<HandlerEntry*> g_handler_table{nullptr};
uint32_t return_address(){return g_entries;}  // entry 0: a guest function called by the host is over

// The kernel's user helpers (Documentation/arch/arm/kernel_user_helpers.rst), which code built for
// ARMv5 and v6 (the ABI "armeabi") calls at fixed addresses for its atomic operations.
constexpr uint32_t kCompareExchange64=0xffff0f60,kMemoryBarrier=0xffff0fa0,kCompareExchange=0xffff0fc0,kGetTls=0xffff0fe0,kHelperVersion=0xffff0ffc;
bool user_helper(uint32_t address){return address==kCompareExchange64 || address==kMemoryBarrier || address==kCompareExchange || address==kGetTls;}
void run_user_helper(State& s,uint32_t address) {
    constexpr uint32_t carry=1u<<29;
    if(address==kGetTls){s.r[0]=s.tpidruro;return;}
    if(address==kMemoryBarrier){std::atomic_thread_fence(std::memory_order_seq_cst);return;}
    bool done;  // r0 = 0 and the carry flag: the exchange was made
    if(address==kCompareExchange){uint32_t old=s.r[0];done=__atomic_compare_exchange_n(at<uint32_t>(s.r[2]),&old,s.r[1],false,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);}
    else{uint64_t old;std::memcpy(&old,at<void>(s.r[0]),8);uint64_t value;std::memcpy(&value,at<void>(s.r[1]),8);
        done=__atomic_compare_exchange_n(at<uint64_t>(s.r[2]),&old,value,false,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);}
    s.r[0]=done?0:1;s.cpsr=done?s.cpsr|carry:s.cpsr&~carry;
}
int classify(uint64_t address) {
    if(address>=kTop)return ADR_ARM_CODE_NONE;
    if(address-g_entries<kEntryBytes)return (address&3)?ADR_ARM_CODE_NONE:ADR_ARM_CODE_HOST;
    if(user_helper(static_cast<uint32_t>(address)))return ADR_ARM_CODE_HOST;
    return adr_arm64::is_code(address)?ADR_ARM_CODE_GUEST:ADR_ARM_CODE_NONE;
}

// ---- the calling thread
struct Thread {State s;uint8_t* stack;size_t stack_size;};
thread_local Thread* t_thread=nullptr;
DWORD g_thread_exit=FLS_OUT_OF_INDEXES;
void WINAPI thread_exit(void* raw) {
    auto* t=static_cast<Thread*>(raw);if(!t)return;
    if(g_kernel.thread_ends)g_kernel.thread_ends();
    if(t->stack)VirtualFree(t->stack,0,MEM_RELEASE);
    if(t==t_thread)t_thread=nullptr;
    delete t;
}
Thread& thread() {
    if(!t_thread){t_thread=new Thread{};t_thread->s.cpsr=kUserMode;FlsSetValue(g_thread_exit,t_thread);}
    return *t_thread;
}
void branch(State& s,uint32_t target){s.cpsr=(target&1)?s.cpsr|kThumb:s.cpsr&~kThumb;s.r[15]=target&~((target&1)?1u:3u);}

// Runs until the return entry is reached with the stack where the call left it.
void run(Thread& t,uint32_t return_sp) {
    const AndroDosArmApi* api=g_api.load(std::memory_order_acquire);AndroDosArmStop stop;
    for(;;) {
        api->run32(&t.s,&stop);
        switch(stop.kind) {
        case ADR_ARM_STOP_SVC:
            if(stop.number==0){g_kernel.system_call(t.s);break;}
            t.s.r[15]-=(t.s.cpsr&kThumb)?2:4;
            g_kernel.stopped(t.s,AndroDosArmStop{ADR_ARM_STOP_ILLEGAL,0,t.s.r[15],0,0});break;
        case ADR_ARM_STOP_HOST_CALL: {
            const auto address=static_cast<uint32_t>(stop.address);
            if(address==return_address()) {
                if(t.s.r[13]!=return_sp)die("ANDRODOS_ARM a guest function returned to the host with another stack pointer (a longjmp over a host function is not supported)");
                return;
            }
            const uint32_t back=t.s.r[14],sp=t.s.r[13];
            if(user_helper(address))run_user_helper(t.s,address);
            else {
                const uint32_t n=(address-g_entries)/4;const HandlerEntry e=g_handler_table.load(std::memory_order_acquire)[n];
                if(!e.handler)die("ANDRODOS_ARM a branch into the host's entry points");
                e.handler(t.s,e.data);
            }
            t.s.r[13]=sp;t.s.r[14]=back;branch(t.s,back);break;
        }
        case ADR_ARM_STOP_INTERRUPT:g_kernel.interrupted(t.s);break;
        default:g_kernel.stopped(t.s,stop);
        }
    }
}
Thread& entered(){adr_bionic::ensure_thread();return thread();}

// ---- calls by signature
struct Typed {const void* function;std::string signature;};
constexpr int kMaxArguments=18;  // on the stack, as adr_arm64_call_host copies them
// guest -> host: the words into System V's registers. The arm64 state's registers stand for them as
// adr_arm64_call_host reads them: x0..x5, then the stack (x6, x7, *sp), v0..v7, and x0 and v0 back.
void call_typed(State& s,uint64_t data) {
    const auto& typed=*reinterpret_cast<const Typed*>(data);const char* signature=typed.signature.c_str();
    uint64_t integers[6]{},stack[kMaxArguments]{};int n_integer=0,n_float=0,n_stack=0,n_slots=0;AndroDosArmState host{};
    struct Slot {uint64_t value;uint32_t guest;bool object;} slots[4];std::vector<int64_t> attributes;
    Arguments in(s);
    for(const char* a=signature+1;*a;++a) {
        uint64_t value;bool floating=false;
        switch(*a) {
        case 'i':case 'p':case 'u':case 'z':case 'h':value=in.word();break;
        case 'n':case 'a':case 's':value=static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(in.word())));break;
        case 'l':value=in.pair();break;
        case 'o':value=reinterpret_cast<uint64_t>(object_of(in.word()));break;
        case 'L':value=reinterpret_cast<uint64_t>(g_references.to_host(in.word()));break;
        case 'E':value=reinterpret_cast<uint64_t>(g_references.env_to_host(in.word()));break;
        case 'I':value=reinterpret_cast<uint64_t>(g_references.interface_to_host(in.word()));break;
        case 'O':case 'N': {
            const uint32_t to=in.word();if(!to){value=0;break;}
            if(n_slots==4)die("ANDRODOS_ARM a signature with too many results");
            slots[n_slots]={*a=='O'?0:static_cast<uint64_t>(static_cast<int64_t>(*at<int32_t>(to))),to,*a=='O'};value=reinterpret_cast<uint64_t>(&slots[n_slots++].value);break;
        }
        case 'A': {
            const uint32_t from=in.word();if(!from){value=0;break;}
            for(const int32_t* w=at<const int32_t>(from);;w+=2){attributes.push_back(w[0]);if(w[0]==0x3038)break;attributes.push_back(w[1]);}
            value=reinterpret_cast<uint64_t>(attributes.data());break;
        }
        case '(': {
            const char* end=a;for(int depth=0;*end;++end){depth+=(*end=='(')-(*end==')');if(!depth)break;}
            value=reinterpret_cast<uint64_t>(host_pointer(in.word(),std::string(a+1,end).c_str()));a=end;break;
        }
        case 'f':value=in.word();floating=true;break;
        case 'd':value=in.pair();floating=true;break;
        default:die("ANDRODOS_ARM a bad signature");
        }
        if(floating && n_float<8){host.v[2*n_float++]=value;continue;}
        if(!floating && n_integer<6){integers[n_integer++]=value;continue;}
        if(n_stack==kMaxArguments)die("ANDRODOS_ARM a signature with too many arguments");
        stack[n_stack++]=value;
    }
    std::memcpy(host.x,integers,sizeof integers);host.x[6]=stack[0];host.x[7]=stack[1];host.sp=reinterpret_cast<uint64_t>(stack+2);
    adr_arm64_call_host(reinterpret_cast<uint64_t>(typed.function),&host,static_cast<uint64_t>(n_stack>2?(n_stack-2+1)&~1:0));
    const uint64_t r=host.x[0];
    for(int i=0;i<n_slots;++i)*at<uint32_t>(slots[i].guest)=slots[i].object?handle_of(reinterpret_cast<void*>(slots[i].value)):static_cast<uint32_t>(slots[i].value);
    switch(signature[0]) {
    case 'v':break;
    case 'p':
        if(r>=kTop)die(("ANDRODOS_ARM a host function returned a pointer that 32-bit code cannot address (signature "+typed.signature+")").c_str());
        set_result(s,static_cast<uint32_t>(r));break;
    case 'i':case 'u':case 'n':set_result(s,static_cast<uint32_t>(r));break;
    case 'z':set_result(s,static_cast<uint8_t>(r));break;
    case 'h':set_result(s,static_cast<uint16_t>(r));break;
    case 'a':set_result(s,static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(r))));break;
    case 's':set_result(s,static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(r))));break;
    case 'l':set_result64(s,r);break;
    case 'o':set_result(s,handle_of(reinterpret_cast<void*>(r)));break;
    case 'L':set_result(s,g_references.to_guest(reinterpret_cast<void*>(r)));break;
    case 't':set_result(s,guest_string(reinterpret_cast<const char*>(r)));break;
    case 'f':set_result(s,static_cast<uint32_t>(host.v[0]));break;
    case 'd':set_result64(s,host.v[0]);break;
    default:die("ANDRODOS_ARM a bad signature");
    }
}
struct GuestTarget {uint32_t function;std::string signature;};
extern "C" void adr_arm32_enter(uint64_t* frame,const GuestTarget* target,const uint64_t* stack) {
    Thread& t=entered();State& s=t.s;const char* signature=target->signature.c_str();
    // A method of Java may have 255 words of arguments.
    uint32_t few[2*kMaxArguments+12]{};std::vector<uint32_t> many;const size_t letters=target->signature.size()-1;uint32_t* words=few;
    if(2*letters+2>sizeof few/4){many.resize(2*letters+2);words=many.data();}
    int n=0,n_integer=0,n_float=0;const bool method=signature[1]=='E';const uint64_t before=method?g_references.enter():0;
    auto next=[&](bool floating){return floating?(n_float<8?frame[6+2*n_float++]:*stack++):(n_integer<6?frame[n_integer++]:*stack++);};
    for(const char* a=signature+1;*a;++a) {
        switch(*a) {
        case 'L':words[n++]=g_references.to_guest(reinterpret_cast<void*>(next(false)));break;
        case 'E':words[n++]=g_references.env_to_guest(reinterpret_cast<void*>(next(false)));break;
        case 'I':words[n++]=g_references.interface_to_guest(reinterpret_cast<void*>(next(false)));break;
        case 't':words[n++]=guest_string(reinterpret_cast<const char*>(next(false)));break;
        case 'V':words[n++]=g_references.vm_to_guest(reinterpret_cast<void*>(next(false)));break;
        case 'l':case 'd':{const uint64_t v=next(*a=='d');n+=n&1;words[n++]=static_cast<uint32_t>(v);words[n++]=static_cast<uint32_t>(v>>32);break;}
        case 'f':words[n++]=static_cast<uint32_t>(next(true));break;
        case 'o':words[n++]=handle_of(reinterpret_cast<void*>(next(false)));break;
        case 'z':words[n++]=static_cast<uint8_t>(next(false));break;
        case 'h':words[n++]=static_cast<uint16_t>(next(false));break;
        case 'a':words[n++]=static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(next(false))));break;
        case 's':words[n++]=static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next(false))));break;
        case 'p':{const uint64_t v=next(false);if(v>=kTop)die(("ANDRODOS_ARM a guest function got a pointer it cannot address (signature "+target->signature+")").c_str());words[n++]=static_cast<uint32_t>(v);break;}
        default:words[n++]=static_cast<uint32_t>(next(false));
        }
    }
    call_words(target->function,words,n);
    const uint64_t pair=s.r[0]|(static_cast<uint64_t>(s.r[1])<<32);
    switch(signature[0]) {
    case 'l':frame[0]=pair;break;
    case 'd':frame[6]=pair;break;
    case 'f':frame[6]=s.r[0];break;
    case 'n':case 'a':case 's':frame[0]=static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(s.r[0])));break;
    case 'o':frame[0]=reinterpret_cast<uint64_t>(object_of(s.r[0]));break;
    case 'L':frame[0]=reinterpret_cast<uint64_t>(g_references.to_host(s.r[0]));break;
    default:frame[0]=s.r[0];
    }
    if(method)g_references.leave(before);
}

// ---- handles for host objects: addresses in a reservation of their own, where nothing else can lie
constexpr size_t kHandleBytes=16u<<20,kHandleStep=16;
std::mutex g_handle_lock;uint32_t g_handles=0;std::vector<void*>& g_objects=*new std::vector<void*>;
std::unordered_map<const void*,uint32_t>& g_handle_of=*new std::unordered_map<const void*,uint32_t>;
}  // namespace

bool active(){return g_api.load(std::memory_order_acquire)!=nullptr;}
bool requested(){static const bool value=[]{wchar_t v[16]{};const DWORD n=GetEnvironmentVariableW(L"ANDRODOS_APP_ABI",v,16);return n>0 && n<16 && !std::wcscmp(v,L"armeabi-v7a");}();return value;}
void set_kernel(const Kernel& kernel){g_kernel=kernel;}
void set_references(const References& references){g_references=references;}
State& state(){return thread().s;}
void interrupt(State* s){if(const auto* api=g_api.load(std::memory_order_acquire))api->interrupt32(s);}

void* low_place(size_t size) {
    size=(size+kGranularity-1)&~(kGranularity-1);
    // The highest free region that holds it: VirtualQuery only looks upwards. The last 64 KiB hold the kernel's helpers.
    constexpr uint64_t top=kTop-kGranularity;uint64_t best=0;
    for(uint64_t at=kGranularity;at<top;) {
        MEMORY_BASIC_INFORMATION m{};if(!VirtualQuery(reinterpret_cast<void*>(at),&m,sizeof m) || !m.RegionSize)break;
        const uint64_t start=reinterpret_cast<uint64_t>(m.BaseAddress),end=std::min<uint64_t>(start+m.RegionSize,top);
        if(m.State==MEM_FREE && end>=size) {
            const uint64_t place=(end-size)&~static_cast<uint64_t>(kGranularity-1);
            if(place>=start && place>=kGranularity)best=place;
        }
        at=start+m.RegionSize;
    }
    if(best)return reinterpret_cast<void*>(best);
    return nullptr;
}
void* low_reserve(size_t size,DWORD type,DWORD protection) {
    if(!size || size>=kTop)return nullptr;
    // Windows 10 1803 and later take the limit; before it, the first free place.
    using Alloc2=PVOID (WINAPI*)(HANDLE,PVOID,SIZE_T,ULONG,ULONG,void*,ULONG);
    static const auto alloc2=reinterpret_cast<Alloc2>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"),"VirtualAlloc2")));
    if(alloc2) {
        struct Requirements {PVOID lowest,highest;SIZE_T alignment;} limits{nullptr,reinterpret_cast<PVOID>(kTop-kGranularity-1),0};
        struct Parameter {uint64_t type;void* pointer;} parameter{1 /*MemExtendedParameterAddressRequirements*/,&limits};
        if(void* p=alloc2(GetCurrentProcess(),nullptr,size,type|MEM_RESERVE|MEM_TOP_DOWN,protection,&parameter,1))return p;
        if(GetLastError()!=ERROR_INVALID_PARAMETER)return nullptr;
    }
    for(int attempt=0;attempt<16;++attempt) {
        void* place=low_place(size);if(!place)return nullptr;
        if(void* p=VirtualAlloc(place,size,type|MEM_RESERVE,protection))return p;
    }
    return nullptr;
}
void thread_stack(uintptr_t& low,uintptr_t& high) {
    Thread& t=thread();
    if(!t.stack) {
        static std::atomic<bool> first{true};
        t.stack_size=first.exchange(false)?kFirstStack:kThreadStack;
        t.stack=static_cast<uint8_t*>(low_reserve(t.stack_size,0,PAGE_NOACCESS));
        // The lowest page stays reserved: running into it is the stack overflow Linux reports.
        if(!t.stack || !VirtualAlloc(t.stack+kPage,t.stack_size-kPage,MEM_COMMIT,PAGE_READWRITE))die("ANDRODOS_ARM no memory for a thread's guest stack");
        t.s.r[13]=low32(t.stack)+static_cast<uint32_t>(t.stack_size-kStackSlack);
    }
    low=reinterpret_cast<uintptr_t>(t.stack)+kPage;high=reinterpret_cast<uintptr_t>(t.stack)+t.stack_size;
}
bool start(std::string& error) {
    static std::mutex lock;std::lock_guard<std::mutex> guard(lock);
    if(active())return true;
    g_thread_exit=FlsAlloc(&thread_exit);
    auto* entries=static_cast<uint32_t*>(low_reserve(kEntryBytes,MEM_COMMIT,PAGE_READWRITE));
    void* handles=low_reserve(kHandleBytes,0,PAGE_NOACCESS);
    if(g_thread_exit==FLS_OUT_OF_INDEXES || !entries || !handles){error="no memory below 4 GB for 32-bit code";return false;}
    for(size_t i=0;i<kEntryBytes/4;++i)entries[i]=0xe12fff1e;  // bx lr, for code that reads what it calls
    DWORD old;VirtualProtect(entries,kEntryBytes,PAGE_READONLY,&old);
    g_entries=low32(entries);g_handles=low32(handles);
    g_handlers.reserve(kMaxEntries);g_handlers.push_back({});g_handler_table.store(g_handlers.data(),std::memory_order_release);
    // The word where the helpers' number is read. Windows may have nothing to spare up there.
    if(auto* page=static_cast<uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(kTop-kGranularity),kGranularity,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE))) {
        *at<uint32_t>(kHelperVersion)=5;VirtualProtect(page,kGranularity,PAGE_READONLY,&old);
    }
    const AndroDosArmApi* api=adr_arm64::load_translator(&classify,error);
    if(!api)return false;
    g_api.store(api,std::memory_order_release);
    adr_bionic::log_line("ANDRODOS_ARM app code is armeabi-v7a: translated by AndroDosArm.dll");
    return true;
}
uint32_t call_words(uint32_t function,const uint32_t* words,int count) {
    Thread& t=thread();State& s=t.s;uintptr_t low,high;if(!s.r[13])thread_stack(low,high);
    const uint32_t pc=s.r[15],cpsr=s.cpsr,lr=s.r[14],old_sp=s.r[13];
    const int on_stack=count>4?count-4:0;const uint32_t sp=(old_sp-static_cast<uint32_t>(on_stack)*4)&~7u;
    std::memcpy(s.r,words,static_cast<size_t>(count<4?count:4)*4);
    if(on_stack)std::memcpy(at<void>(sp),words+4,static_cast<size_t>(on_stack)*4);
    s.r[13]=sp;s.r[14]=return_address();s.cpsr=kUserMode;branch(s,function);
    run(t,sp);
    s.r[15]=pc;s.r[14]=lr;s.r[13]=old_sp;s.cpsr=cpsr;
    return s.r[0];
}
uint32_t guest_function(Handler handler,uint64_t data) {
    std::lock_guard<std::mutex> guard(g_entry_lock);
    const size_t n=g_handlers.size();if(n>=kMaxEntries)die("ANDRODOS_ARM too many host entry points");
    g_handlers.push_back({handler,data});  // never moves: the capacity is reserved
    return g_entries+static_cast<uint32_t>(n*4);
}
uint32_t host_function(const void* function,const char* signature) {
    if(!function)return 0;
    static std::mutex lock;static auto& known=*new std::map<std::pair<const void*,std::string>,uint32_t>;
    std::lock_guard<std::mutex> guard(lock);auto& slot=known[{function,signature}];
    if(!slot)slot=guest_function(&call_typed,reinterpret_cast<uint64_t>(new Typed{function,signature}));
    return slot;
}
void* host_pointer(uint32_t function,const char* signature) {
    if(!function)return nullptr;
    static std::mutex lock;static auto& known=*new std::map<std::pair<uint32_t,std::string>,void*>;
    std::lock_guard<std::mutex> guard(lock);auto& slot=known[{function,signature}];
    if(!slot)slot=adr_arm64::make_thunk(reinterpret_cast<uint64_t>(new GuestTarget{function,signature}),reinterpret_cast<uint64_t>(&adr_arm32_entry));
    return slot;
}
uint32_t handle_of(const void* object) {
    if(reinterpret_cast<uintptr_t>(object)<kTop)return low32(object);
    std::lock_guard<std::mutex> guard(g_handle_lock);auto& handle=g_handle_of[object];
    if(!handle) {
        if(g_objects.size()>=kHandleBytes/kHandleStep)die("ANDRODOS_ARM too many handles for host objects");
        handle=g_handles+static_cast<uint32_t>(g_objects.size()*kHandleStep);g_objects.push_back(const_cast<void*>(object));
    }
    return handle;
}
void* object_of(uint32_t handle) {
    if(handle-g_handles>=kHandleBytes)return at<void>(handle);
    std::lock_guard<std::mutex> guard(g_handle_lock);const size_t n=(handle-g_handles)/kHandleStep;
    return n<g_objects.size()?g_objects[n]:nullptr;
}
uint32_t guest_string(const char* text) {
    if(!text)return 0;
    if(reinterpret_cast<uintptr_t>(text)<kTop)return low32(text);
    static std::mutex lock;static auto& known=*new std::unordered_map<std::string,uint32_t>;static char* block=nullptr;static size_t used=0;
    constexpr size_t kBlock=kGranularity;
    std::lock_guard<std::mutex> guard(lock);const std::string value(text);auto& slot=known[value];
    if(slot)return slot;
    char* to;
    if(value.size()+1>kBlock/4) {
        to=static_cast<char*>(low_reserve(value.size()+1,MEM_COMMIT,PAGE_READWRITE));
    } else {
        if(!block || used+value.size()+1>kBlock){block=static_cast<char*>(low_reserve(kBlock,MEM_COMMIT,PAGE_READWRITE));used=0;}
        to=block?block+used:nullptr;used+=value.size()+1;
    }
    if(!to)die("ANDRODOS_ARM no memory below 4 GB for a string");
    std::memcpy(to,value.c_str(),value.size()+1);return slot=low32(to);
}
[[noreturn]] void run_thread(const State& start) {
    Thread& t=thread();t.s=start;
    run(t,~0u);  // ends in the exit system call
    die("ANDRODOS_ARM a guest thread returned");
}
}  // namespace adr_arm32
