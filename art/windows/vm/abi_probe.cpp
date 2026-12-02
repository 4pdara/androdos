// Native Windows TLS/ABI integration; this does not create an ART VM.
#include "thread_tls.h"
#include "runtime_abi.h"
#include "asm_defines.h"
#include <windows.h>
#include <pthread.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" void* androdos_windows_asm_current_thread();
extern "C" ART_RUNTIME_ABI int androdos_windows_tls_fields_probe(void*);
extern "C" ART_RUNTIME_ABI int androdos_windows_tls_rsp_probe(void*);
namespace {
std::atomic<unsigned> failures{0}, switches{0}, faults{0}, tls_errors{0}, abi_errors{0};
DWORD_PTR affinity=0;
struct State { uint64_t cookie; void* page; void* teb; };
struct Pair { uint64_t low,high; };
__attribute__((noinline)) Pair windows_pair(uint64_t a,uint64_t b,uint64_t c,uint64_t d,
                                           uint64_t e,uint64_t f,double x,double y) {
    LARGE_INTEGER counter{};
    if(!QueryPerformanceCounter(&counter))failures.fetch_add(1);
    return {a+3*b+5*c+7*d+11*e+13*f+static_cast<uint64_t>(x*2+y*4),a^b^c^d^e^f};
}
void check(bool v, const char* msg) { if (!v) { std::fprintf(stderr,"FAIL %s\n",msg); std::exit(1); } }
__attribute__((sysv_abi,noinline)) uint64_t sysv_call(uint64_t a,uint64_t b,uint64_t c,uint64_t d,
                                                     uint64_t e,uint64_t f,double x,double y) {
    LARGE_INTEGER counter{};
    if (!QueryPerformanceCounter(&counter)) failures.fetch_add(1);
    return a+3*b+5*c+7*d+11*e+13*f+static_cast<uint64_t>(x*2+y*4);
}
__attribute__((noinline)) uint64_t read_page(const volatile uint64_t* p) { return *p; }
void check_tls(State* state) {
    SetLastError(0x1042);
    if (art::windows::CurrentArtThread()!=state || androdos_windows_asm_current_thread()!=state ||
        GetLastError()!=0x1042 || NtCurrentTeb()!=state->teb) {
        failures.fetch_add(1);tls_errors.fetch_add(1);
    }
}
LONG CALLBACK handle_fault(EXCEPTION_POINTERS* info) {
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
        info->ExceptionRecord->NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
    auto* state=static_cast<State*>(art::windows::CurrentArtThread());
    if (!state || reinterpret_cast<void*>(info->ExceptionRecord->ExceptionInformation[1]) != state->page)
        return EXCEPTION_CONTINUE_SEARCH;
    check_tls(state);
    if (sysv_call(1,2,3,4,5,6,7.5,8.5)!=232) {failures.fetch_add(1);abi_errors.fetch_add(1);}
    DWORD old=0;
    if (!VirtualProtect(state->page,4096,PAGE_READWRITE,&old)) return EXCEPTION_CONTINUE_SEARCH;
    faults.fetch_add(1);
    return EXCEPTION_CONTINUE_EXECUTION;
}
void* worker(void* argument) {
    const auto id=reinterpret_cast<uintptr_t>(argument);
    if(!SetThreadAffinityMask(GetCurrentThread(),affinity)){failures.fetch_add(1);return nullptr;}
    SetLastError(0x1042);
    if(art::windows::CurrentArtThread()!=nullptr || androdos_windows_asm_current_thread()!=nullptr ||
       GetLastError()!=0x1042){failures.fetch_add(1);tls_errors.fetch_add(1);}
    State state{0x11770000ULL+id,VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE),NtCurrentTeb()};
    if (!state.page || art::windows::SetCurrentArtThread(&state)!=0) { failures.fetch_add(1); return nullptr; }
    *static_cast<uint64_t*>(state.page)=state.cookie;
    alignas(16) unsigned char thread_fields[1024]{};
    static_assert(THREAD_SELF_OFFSET+sizeof(void*)<=sizeof(thread_fields));
    static_assert(THREAD_TOP_QUICK_FRAME_OFFSET+sizeof(void*)<=sizeof(thread_fields));
    static_assert(THREAD_ID_OFFSET+sizeof(uint32_t)<=sizeof(thread_fields));
    void* fixture=thread_fields;
    const uint32_t fixture_id=0xfedcba98;
    std::memcpy(thread_fields+THREAD_SELF_OFFSET,&fixture,sizeof(fixture));
    std::memcpy(thread_fields+THREAD_ID_OFFSET,&fixture_id,sizeof(fixture_id));
    for (unsigned i=0;i<2000;++i) {
        check_tls(&state);
        if (sysv_call(1,2,3,4,5,6,7.5,8.5)!=232) {failures.fetch_add(1);abi_errors.fetch_add(1);}
        const auto pair=art::windows::SysVBridge<&windows_pair>::pointer(1,2,3,4,5,6,7.5,8.5);
        if(pair.low!=232 || pair.high!=7){failures.fetch_add(1);abi_errors.fetch_add(1);}
        const auto bound=art::windows::SetCurrentArtThread(fixture);
        const auto fields=bound==0 ? androdos_windows_tls_fields_probe(fixture) : 1;
        const auto rsp=bound==0 ? androdos_windows_tls_rsp_probe(fixture) : 1;
        const auto restored=art::windows::SetCurrentArtThread(&state);
        if(bound || fields || rsp || restored){failures.fetch_add(1);tls_errors.fetch_add(1);}
        if (SwitchToThread()) switches.fetch_add(1);
        if (i%64==0) Sleep(1);
    }
    DWORD old=0;
    if (!VirtualProtect(state.page,4096,PAGE_NOACCESS,&old) ||
        read_page(static_cast<volatile uint64_t*>(state.page))!=state.cookie) failures.fetch_add(1);
    check_tls(&state);
    if(art::windows::SetCurrentArtThread(nullptr)!=0 || art::windows::CurrentArtThread()!=nullptr ||
       androdos_windows_asm_current_thread()!=nullptr){failures.fetch_add(1);tls_errors.fetch_add(1);}
    VirtualFree(state.page,0,MEM_RELEASE);
    return nullptr;
}
}
int main() {
    check(art::windows::CurrentArtThread()==nullptr && androdos_windows_asm_current_thread()==nullptr,
          "unattached native TLS");
    check(art::windows::SetCurrentArtThread(nullptr)==ERROR_INVALID_STATE,"reject bind before initialization");
    check(art::windows::InitializeThreadTls()==0,"initialize native PE TLS");
    void* original_teb=NtCurrentTeb();
    DWORD_PTR process_mask=0,system_mask=0;
    check(GetProcessAffinityMask(GetCurrentProcess(),&process_mask,&system_mask)!=0 && process_mask!=0,"process affinity");
    affinity=process_mask & (~process_mask+1);
    auto* handler=AddVectoredExceptionHandler(1,handle_fault);check(handler!=nullptr,"native exception handler");
    pthread_t workers[8];
    for (uintptr_t i=0;i<8;++i) check(pthread_create(&workers[i],nullptr,worker,reinterpret_cast<void*>(i+1))==0,"create ABI worker");
    for (auto thread:workers) check(pthread_join(thread,nullptr)==0,"join ABI worker");
    check(RemoveVectoredExceptionHandler(handler)!=0,"remove ABI handler");
    check(art::windows::CurrentArtThread()==nullptr && androdos_windows_asm_current_thread()==nullptr &&
          NtCurrentTeb()==original_teb,"main TLS and TEB unchanged");
    std::fprintf(stderr,"ABI diagnostics failures=%u tls_errors=%u abi_errors=%u faults=%u switches=%u\n",
                 failures.load(),tls_errors.load(),abi_errors.load(),faults.load(),switches.load());
    check(failures.load()==0 && faults.load()==8 && switches.load()>0,"native TLS isolation, ABI calls and hardware fault delivery");
    std::printf("{\"passed\":true,\"native_pe_tls\":true,\"assembly_tls\":true,\"workers\":8,\"switches\":%u,"
                "\"hardware_faults\":%u,\"sysv_to_windows_calls\":true,\"sysv_struct_returns\":true,"
                "\"expanded_tls_field_access\":true,\"gs_teb_preserved\":true,"
                "\"art_vm_created\":false,\"java_executed\":false}\n",switches.load(),faults.load());
}
