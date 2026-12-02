// Hardware/ABI experiment for the native Windows ART port, not a VM probe.
#include <windows.h>
#include <pthread.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {
std::atomic<unsigned> failures{0}, switches{0}, faults{0}, fs_errors{0}, abi_errors{0};
DWORD_PTR affinity=0;
DWORD slot = TLS_OUT_OF_INDEXES;
struct State { uint64_t cookie; void* page; void* teb; };
uintptr_t fs_base() { uintptr_t v; __asm__ volatile("rdfsbase %0" : "=r"(v) :: "memory"); return v; }
void set_fs(uintptr_t v) { __asm__ volatile("wrfsbase %0" :: "r"(v) : "memory"); }
uint64_t fs_cookie() { uint64_t v; __asm__ volatile("movq %%fs:0, %0" : "=r"(v) :: "memory"); return v; }
void check(bool v, const char* msg) { if (!v) { std::fprintf(stderr,"FAIL %s\n",msg); std::exit(1); } }
__attribute__((sysv_abi,noinline)) uint64_t sysv_call(uint64_t a,uint64_t b,uint64_t c,uint64_t d,
                                                     uint64_t e,uint64_t f,double x,double y) {
    LARGE_INTEGER counter{};
    if (!QueryPerformanceCounter(&counter)) failures.fetch_add(1);
    return a+3*b+5*c+7*d+11*e+13*f+static_cast<uint64_t>(x*2+y*4);
}
__attribute__((noinline)) uint64_t read_page(const volatile uint64_t* p) { return *p; }
LONG CALLBACK handle_fault(EXCEPTION_POINTERS* info) {
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
        info->ExceptionRecord->NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
    auto* state=static_cast<State*>(TlsGetValue(slot));
    if (!state || reinterpret_cast<void*>(info->ExceptionRecord->ExceptionInformation[1]) != state->page)
        return EXCEPTION_CONTINUE_SEARCH;
    if (fs_base()!=reinterpret_cast<uintptr_t>(state) || fs_cookie()!=state->cookie || NtCurrentTeb()!=state->teb)
        {failures.fetch_add(1);fs_errors.fetch_add(1);}
    if (sysv_call(1,2,3,4,5,6,7.5,8.5)!=232) {failures.fetch_add(1);abi_errors.fetch_add(1);}
    DWORD old=0;
    if (!VirtualProtect(state->page,4096,PAGE_READWRITE,&old)) return EXCEPTION_CONTINUE_SEARCH;
    faults.fetch_add(1);
    return EXCEPTION_CONTINUE_EXECUTION;
}
void* worker(void* argument) {
    const auto id=reinterpret_cast<uintptr_t>(argument);
    if(!SetThreadAffinityMask(GetCurrentThread(),affinity)){failures.fetch_add(1);return nullptr;}
    const auto before=fs_base();
    State state{0x11770000ULL+id,VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE),NtCurrentTeb()};
    if (!state.page || !TlsSetValue(slot,&state)) { failures.fetch_add(1); return nullptr; }
    *static_cast<uint64_t*>(state.page)=state.cookie;
    set_fs(reinterpret_cast<uintptr_t>(&state));
    for (unsigned i=0;i<2000;++i) {
        if (fs_base()!=reinterpret_cast<uintptr_t>(&state) || fs_cookie()!=state.cookie || NtCurrentTeb()!=state.teb)
            {failures.fetch_add(1);fs_errors.fetch_add(1);}
        if (sysv_call(1,2,3,4,5,6,7.5,8.5)!=232) {failures.fetch_add(1);abi_errors.fetch_add(1);}
        if (SwitchToThread()) switches.fetch_add(1);
        if (i%64==0) Sleep(1);
    }
    DWORD old=0;
    if (!VirtualProtect(state.page,4096,PAGE_NOACCESS,&old) ||
        read_page(static_cast<volatile uint64_t*>(state.page))!=state.cookie) failures.fetch_add(1);
    if (fs_base()!=reinterpret_cast<uintptr_t>(&state) || fs_cookie()!=state.cookie || NtCurrentTeb()!=state.teb)
        {failures.fetch_add(1);fs_errors.fetch_add(1);}
    set_fs(before);
    if (fs_base()!=before) failures.fetch_add(1);
    TlsSetValue(slot,nullptr);
    VirtualFree(state.page,0,MEM_RELEASE);
    return nullptr;
}
}
int main() {
    if (!IsProcessorFeaturePresent(PF_RDWRFSGSBASE_AVAILABLE)) {
        std::puts("{\"passed\":false,\"fsgsbase_available\":false,\"art_vm_created\":false,\"java_executed\":false}");
        return 77;
    }
    const auto original=fs_base();
    DWORD_PTR process_mask=0,system_mask=0;
    check(GetProcessAffinityMask(GetCurrentProcess(),&process_mask,&system_mask)!=0 && process_mask!=0,"process affinity");
    affinity=process_mask & (~process_mask+1);
    slot=TlsAlloc(); check(slot!=TLS_OUT_OF_INDEXES,"allocate probe TLS");
    auto* handler=AddVectoredExceptionHandler(1,handle_fault);check(handler!=nullptr,"native exception handler");
    pthread_t workers[8];
    for (uintptr_t i=0;i<8;++i) check(pthread_create(&workers[i],nullptr,worker,reinterpret_cast<void*>(i+1))==0,"create ABI worker");
    for (auto thread:workers) check(pthread_join(thread,nullptr)==0,"join ABI worker");
    check(RemoveVectoredExceptionHandler(handler)!=0,"remove ABI handler");
    check(TlsFree(slot)!=0,"release probe TLS");
    const auto final_fs=fs_base();set_fs(original);
    std::fprintf(stderr,"ABI diagnostics failures=%u fs_errors=%u abi_errors=%u faults=%u switches=%u main_fs_changed=%u\n",
                 failures.load(),fs_errors.load(),abi_errors.load(),faults.load(),switches.load(),final_fs!=original);
    check(final_fs==original,"main FS unchanged");
    check(failures.load()==0 && faults.load()==8 && switches.load()>0,"FS isolation, ABI calls and hardware fault delivery");
    std::printf("{\"passed\":true,\"fsgsbase_available\":true,\"workers\":8,\"switches\":%u,"
                "\"hardware_faults\":%u,\"sysv_to_windows_calls\":true,\"gs_teb_preserved\":true,"
                "\"art_vm_created\":false,\"java_executed\":false}\n",switches.load(),faults.load());
}
