// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See guest_arm64.hpp.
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
#include <shared_mutex>
#include <unordered_map>
#include <vector>

extern "C" {
// System V call of `function` with the arguments of an AAPCS64 call; the results go to x0, x1, v0, v1.
void adr_arm64_call_host(uint64_t function,AndroDosArmState* s,uint64_t stack_words);
void adr_arm64_entry();
}
static_assert(offsetof(AndroDosArmState,sp)==248 && offsetof(AndroDosArmState,v)==272,"the assembly below");
asm(R"(
    .text
    .globl adr_arm64_call_host
    .p2align 4
adr_arm64_call_host:
    pushq %rbp
    movq %rsp, %rbp
    pushq %rbx
    pushq %rdi
    pushq %rsi
    subq $168, %rsp
    movdqa %xmm6, 0(%rsp)
    movdqa %xmm7, 16(%rsp)
    movdqa %xmm8, 32(%rsp)
    movdqa %xmm9, 48(%rsp)
    movdqa %xmm10, 64(%rsp)
    movdqa %xmm11, 80(%rsp)
    movdqa %xmm12, 96(%rsp)
    movdqa %xmm13, 112(%rsp)
    movdqa %xmm14, 128(%rsp)
    movdqa %xmm15, 144(%rsp)
    movq %rcx, %r11
    movq %rdx, %rbx
    subq $144, %rsp
    movq 48(%rbx), %rax
    movq %rax, 0(%rsp)
    movq 56(%rbx), %rax
    movq %rax, 8(%rsp)
    movq 248(%rbx), %rcx
    xorl %edx, %edx
1:  cmpq %r8, %rdx
    jae 2f
    movq (%rcx,%rdx,8), %rax
    movq %rax, 16(%rsp,%rdx,8)
    incq %rdx
    jmp 1b
2:  movups 272(%rbx), %xmm0
    movups 288(%rbx), %xmm1
    movups 304(%rbx), %xmm2
    movups 320(%rbx), %xmm3
    movups 336(%rbx), %xmm4
    movups 352(%rbx), %xmm5
    movups 368(%rbx), %xmm6
    movups 384(%rbx), %xmm7
    movq 0(%rbx), %rdi
    movq 8(%rbx), %rsi
    movq 16(%rbx), %rdx
    movq 24(%rbx), %rcx
    movq 32(%rbx), %r8
    movq 40(%rbx), %r9
    movl $8, %eax
    callq *%r11
    movq %rax, 0(%rbx)
    movq %rdx, 8(%rbx)
    movups %xmm0, 272(%rbx)
    movups %xmm1, 288(%rbx)
    addq $144, %rsp
    movdqa 0(%rsp), %xmm6
    movdqa 16(%rsp), %xmm7
    movdqa 32(%rsp), %xmm8
    movdqa 48(%rsp), %xmm9
    movdqa 64(%rsp), %xmm10
    movdqa 80(%rsp), %xmm11
    movdqa 96(%rsp), %xmm12
    movdqa 112(%rsp), %xmm13
    movdqa 128(%rsp), %xmm14
    movdqa 144(%rsp), %xmm15
    addq $168, %rsp
    popq %rsi
    popq %rdi
    popq %rbx
    popq %rbp
    ret

    # A System V call of the guest function in r11. Frame: rdi rsi rdx rcx r8 r9, xmm0-7.
    .globl adr_arm64_entry
    .p2align 4
adr_arm64_entry:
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
    callq adr_arm64_enter
    addq $32, %rsp
    movq 0(%rsp), %rax
    movq 8(%rsp), %rdx
    movdqa 48(%rsp), %xmm0
    movdqa 64(%rsp), %xmm1
    leave
    ret
)");

namespace adr_arm64 {
namespace {
constexpr uint32_t kSystemCall=0,kReturn=0xffff;  // immediates of svc; between them, guest_function's handlers
constexpr size_t kPage=4096,kThreadStack=1u<<20,kFirstStack=8u<<20,kStackSlack=512;
constexpr uint32_t svc(uint32_t n){return 0xd4000001u|(n<<5);}

std::atomic<const AndroDosArmApi*> g_api{nullptr},g_loaded{nullptr};  // g_loaded: for 32-bit code too
Kernel g_kernel{};
[[noreturn]] void die(const char* message){if(g_kernel.fatal)g_kernel.fatal(message);std::fprintf(stderr,"%s\n",message);std::fflush(stderr);TerminateProcess(GetCurrentProcess(),134);for(;;)Sleep(INFINITE);}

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
    if(!t_thread){t_thread=new Thread{};FlsSetValue(g_thread_exit,t_thread);}
    return *t_thread;
}

// ---- guest code ranges
std::shared_mutex g_code_lock;std::map<uint64_t,uint64_t>& g_code=*new std::map<uint64_t,uint64_t>;  // start -> end, disjoint
bool executable_host(uint64_t address) {
    MEMORY_BASIC_INFORMATION m{};
    return VirtualQuery(reinterpret_cast<const void*>(address),&m,sizeof m) && m.State==MEM_COMMIT &&
        (m.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY));
}
int classify(uint64_t address) {
    if(is_code(address))return (address&3)?ADR_ARM_CODE_NONE:ADR_ARM_CODE_GUEST;
    return executable_host(address)?ADR_ARM_CODE_HOST:ADR_ARM_CODE_NONE;
}
void translator_log(const char* line){adr_bionic::log_line("%s",line);}

// ---- guest addresses that stand for the host: "svc #n; ret" pairs
struct HandlerEntry {Handler handler;uint64_t data;};
std::mutex g_stub_lock;uint32_t* g_stubs=nullptr;std::vector<HandlerEntry>& g_handlers=*new std::vector<HandlerEntry>;
constexpr size_t kStubBytes=65536;std::atomic<HandlerEntry*> g_handler_table{nullptr};uint32_t* g_return=nullptr;
constexpr size_t kMaxHandlers=kStubBytes/8-2;

// The words of the caller's stack arguments that can be read: 16, or up to the end of the stack
// memory (a coroutine's stack may end right there).
uint64_t readable_words(uint64_t sp) {
    const uint64_t room=(kPage-(sp&(kPage-1)))/8;
    if(room>=16)return 16;
    MEMORY_BASIC_INFORMATION m{};const uint64_t next=(sp|(kPage-1))+1;
    const bool readable=VirtualQuery(reinterpret_cast<const void*>(next),&m,sizeof m) && m.State==MEM_COMMIT && !(m.Protect&(PAGE_NOACCESS|PAGE_GUARD));
    return readable?16:room;
}
// Runs until a return stub is reached with the stack where the call left it.
void run(Thread& t,uint64_t return_sp) {
    const AndroDosArmApi* api=g_api.load(std::memory_order_acquire);AndroDosArmStop stop;
    for(;;) {
        api->run(&t.s,&stop);
        switch(stop.kind) {
        case ADR_ARM_STOP_SVC:
            if(stop.number==kSystemCall)g_kernel.system_call(t.s);
            else if(stop.number==kReturn) {
                if(t.s.sp!=return_sp)die("ANDRODOS_ARM a guest function returned to the host with another stack pointer (a longjmp over a host function is not supported)");
                return;
            } else {
                HandlerEntry* table=g_handler_table.load(std::memory_order_acquire);
                // Only the stubs' own numbers: an app's svc with an immediate is no system call here.
                if(stop.number>kMaxHandlers || t.s.pc-4-reinterpret_cast<uint64_t>(g_stubs)>=kStubBytes)
                    {AndroDosArmStop illegal{ADR_ARM_STOP_ILLEGAL,0,t.s.pc-4,0,0};t.s.pc-=4;g_kernel.stopped(t.s,illegal);break;}
                const HandlerEntry e=table[stop.number];
                const uint64_t back=t.s.pc,sp=t.s.sp,lr=t.s.x[30];e.handler(t.s,e.data);t.s.pc=back;t.s.sp=sp;t.s.x[30]=lr;
            }
            break;
        case ADR_ARM_STOP_HOST_CALL: {
            const uint64_t back=t.s.x[30],sp=t.s.sp;
            adr_arm64_call_host(stop.address,&t.s,readable_words(sp));
            t.s.pc=back;t.s.x[30]=back;t.s.sp=sp;break;
        }
        case ADR_ARM_STOP_INTERRUPT:g_kernel.interrupted(t.s);break;
        default:g_kernel.stopped(t.s,stop);
        }
    }
}
// The caller has set the arguments (and any on the stack below `sp`).
void call_prepared(Thread& t,uint64_t function,uint64_t sp) {
    State& s=t.s;const uint64_t pc=s.pc,back=s.x[30],old_sp=s.sp;
    s.sp=sp;s.x[30]=reinterpret_cast<uint64_t>(g_return);s.pc=function;
    run(t,sp);
    s.pc=pc;s.x[30]=back;s.sp=old_sp;
}
Thread& entered(){adr_bionic::ensure_thread();return thread();}
}  // namespace

bool active(){return g_api.load(std::memory_order_acquire)!=nullptr;}
bool requested(){static const bool value=[]{wchar_t v[12]{};return GetEnvironmentVariableW(L"ANDRODOS_APP_ABI",v,12)==9 && !std::wcscmp(v,L"arm64-v8a");}();return value;}
void set_kernel(const Kernel& kernel){g_kernel=kernel;}
State& state(){return thread().s;}
void interrupt(State* s){if(const auto* api=g_api.load(std::memory_order_acquire))api->interrupt(s);}
void thread_stack(uintptr_t& low,uintptr_t& high) {
    Thread& t=thread();
    if(!t.stack) {
        static std::atomic<bool> first{true};
        t.stack_size=first.exchange(false)?kFirstStack:kThreadStack;
        t.stack=static_cast<uint8_t*>(VirtualAlloc(nullptr,t.stack_size,MEM_RESERVE,PAGE_NOACCESS));
        // The lowest page stays reserved: running into it is the stack overflow Linux reports.
        if(!t.stack || !VirtualAlloc(t.stack+kPage,t.stack_size-kPage,MEM_COMMIT,PAGE_READWRITE))die("ANDRODOS_ARM no memory for a thread's guest stack");
        t.s.sp=reinterpret_cast<uint64_t>(t.stack)+t.stack_size-kStackSlack;
    }
    low=reinterpret_cast<uintptr_t>(t.stack)+kPage;high=reinterpret_cast<uintptr_t>(t.stack)+t.stack_size;
}
const AndroDosArmApi* load_translator(int (*classifier)(uint64_t),std::string& error) {
    // Beside the module that holds this code.
    HMODULE self=nullptr;wchar_t path[1024]{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(reinterpret_cast<void*>(&adr_arm64_entry)),&self);
    const DWORD n=GetModuleFileNameW(self,path,1000);
    std::wstring file(path,n);file=file.substr(0,file.find_last_of(L"\\/")+1)+L"AndroDosArm.dll";
    HMODULE module=LoadLibraryExW(file.c_str(),nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);
    if(!module){error="AndroDosArm.dll could not be loaded (error "+std::to_string(GetLastError())+")";return nullptr;}
    const auto begin=reinterpret_cast<AndroDosArmStartFunction>(reinterpret_cast<void*>(GetProcAddress(module,"AndroDosArmStart")));
    const AndroDosArmConfig config{ADR_ARM_API_VERSION,sizeof(AndroDosArmConfig),size_t{64}<<20,classifier,&translator_log};
    const AndroDosArmApi* api=begin?begin(&config):nullptr;
    if(!api || api->version!=ADR_ARM_API_VERSION || api->size!=sizeof(AndroDosArmApi)){error="AndroDosArm.dll does not match this engine";return nullptr;}
    g_loaded.store(api,std::memory_order_release);return api;
}
bool start(std::string& error) {
    static std::mutex lock;std::lock_guard<std::mutex> guard(lock);
    if(active())return true;
    const AndroDosArmApi* api=load_translator(&classify,error);if(!api)return false;
    g_thread_exit=FlsAlloc(&thread_exit);
    g_stubs=static_cast<uint32_t*>(VirtualAlloc(nullptr,kStubBytes,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    if(g_thread_exit==FLS_OUT_OF_INDEXES || !g_stubs){error="no memory for the arm64 stubs";return false;}
    g_handlers.reserve(kMaxHandlers+1);g_handlers.push_back({});
    g_handler_table.store(g_handlers.data(),std::memory_order_release);
    g_return=g_stubs+kStubBytes/4-2;g_return[0]=svc(kReturn);g_return[1]=0xd65f03c0u;
    add_code(reinterpret_cast<uint64_t>(g_stubs),reinterpret_cast<uint64_t>(g_stubs)+kStubBytes);
    g_api.store(api,std::memory_order_release);
    adr_bionic::log_line("ANDRODOS_ARM app code is arm64-v8a: translated by AndroDosArm.dll");
    return true;
}

void add_code(uint64_t start,uint64_t end) {
    if(start>=end)return;
    remove_code(start,end);
    std::unique_lock<std::shared_mutex> guard(g_code_lock);g_code[start]=end;
}
void remove_code(uint64_t start,uint64_t end) {
    if(start>=end)return;
    bool changed=false;
    {
        std::unique_lock<std::shared_mutex> guard(g_code_lock);
        auto it=g_code.upper_bound(start);if(it!=g_code.begin())--it;
        while(it!=g_code.end() && it->first<end) {
            const uint64_t a=it->first,b=it->second;
            if(b<=start){++it;continue;}
            it=g_code.erase(it);changed=true;
            if(a<start)g_code[a]=start;
            if(b>end){g_code[end]=b;break;}
        }
    }
    if(changed)invalidate(start,end-start);
}
bool is_code(uint64_t address) {
    std::shared_lock<std::shared_mutex> guard(g_code_lock);
    auto it=g_code.upper_bound(address);if(it==g_code.begin())return false;
    --it;return address<it->second;
}
void invalidate(uint64_t start,uint64_t length){if(const auto* api=g_loaded.load(std::memory_order_acquire))api->invalidate(start,length);}

uint64_t call_guest(uint64_t function,const uint64_t* arguments,int count,uint64_t x8) {
    Thread& t=thread();uintptr_t low,high;if(!t.s.sp)thread_stack(low,high);
    for(int i=0;i<count && i<8;++i)t.s.x[i]=arguments[i];
    t.s.x[8]=x8;
    call_prepared(t,function,t.s.sp&~uint64_t{15});
    return t.s.x[0];
}
extern "C" void adr_arm64_enter(uint64_t* frame,uint64_t function,const uint64_t* stack) {
    Thread& t=entered();State& s=t.s;uintptr_t low,high;if(!s.sp)thread_stack(low,high);
    std::memcpy(s.x,frame,48);s.x[6]=stack[0];s.x[7]=stack[1];
    std::memcpy(s.v,frame+6,128);
    const uint64_t sp=(s.sp-16*8)&~uint64_t{15};
    const uint64_t words=readable_words(reinterpret_cast<uint64_t>(stack+2));
    std::memcpy(reinterpret_cast<void*>(sp),stack+2,words*8);
    call_prepared(t,function,sp);
    std::memcpy(frame,s.x,16);std::memcpy(frame+6,s.v,32);
}
void* host_pointer(uint64_t function) {
    if(!function)return nullptr;
    static std::mutex lock;static auto& known=*new std::unordered_map<uint64_t,void*>;
    std::lock_guard<std::mutex> guard(lock);auto& slot=known[function];
    if(!slot)slot=make_thunk(function,reinterpret_cast<uint64_t>(&adr_arm64_entry));
    return slot;
}
void* make_thunk(uint64_t value,uint64_t entry) {
    // "mov r11, value; mov rax, entry; jmp rax" in sections mapped twice (written through one
    // view, executed through the other), as app_native.cpp's.
    static std::mutex lock;
    static uint8_t* write=nullptr;static uint8_t* execute=nullptr;static size_t used=0;constexpr size_t kSection=65536;
    std::lock_guard<std::mutex> guard(lock);
    if(!execute || used+32>kSection) {
        HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_EXECUTE_READWRITE|SEC_COMMIT,0,kSection,nullptr);
        if(!section)die("ANDRODOS_ARM no memory for call thunks");
        write=static_cast<uint8_t*>(MapViewOfFile(section,FILE_MAP_WRITE,0,0,kSection));
        execute=static_cast<uint8_t*>(MapViewOfFile(section,FILE_MAP_READ|FILE_MAP_EXECUTE,0,0,kSection));
        CloseHandle(section);used=0;
        if(!write || !execute)die("ANDRODOS_ARM no memory for call thunks");
    }
    uint8_t code[23]={0x49,0xbb,0,0,0,0,0,0,0,0,0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0,0x90};
    std::memcpy(code+2,&value,8);std::memcpy(code+12,&entry,8);std::memcpy(write+used,code,sizeof code);
    void* const slot=execute+used;used+=32;FlushInstructionCache(GetCurrentProcess(),slot,sizeof code);
    return slot;
}
uint64_t guest_function(Handler handler,uint64_t data) {
    std::lock_guard<std::mutex> guard(g_stub_lock);
    const size_t n=g_handlers.size();if(n>=kMaxHandlers)die("ANDRODOS_ARM too many host entry points");
    g_handlers.push_back({handler,data});  // never moves: the capacity is reserved
    uint32_t* at=g_stubs+n*2;at[1]=0xd65f03c0u;std::atomic_thread_fence(std::memory_order_release);at[0]=svc(static_cast<uint32_t>(n));
    return reinterpret_cast<uint64_t>(at);
}
bool redirect_execution(EXCEPTION_POINTERS* info) {
    const auto* api=g_api.load(std::memory_order_acquire);const EXCEPTION_RECORD& r=*info->ExceptionRecord;CONTEXT& c=*info->ContextRecord;
    if(!api || r.ExceptionCode!=EXCEPTION_ACCESS_VIOLATION || r.NumberParameters<2 || r.ExceptionInformation[0]!=8 || r.ExceptionInformation[1]!=c.Rip || !is_code(c.Rip))return false;
    static std::atomic<uint32_t> count{0};const uint32_t n=++count;
    if(n==1 || n==1000 || n==100000)adr_bionic::log_line("ANDRODOS_ARM host code called a guest function pointer directly (call %u)",n);
    c.R11=c.Rip;c.Rip=reinterpret_cast<uint64_t>(&adr_arm64_entry);
    return true;
}
[[noreturn]] void run_thread(const State& start) {
    Thread& t=thread();t.s=start;
    run(t,~uint64_t{0});  // ends in the exit system call
    die("ANDRODOS_ARM a guest thread returned");
}
}  // namespace adr_arm64
