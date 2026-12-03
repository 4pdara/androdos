#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace {
using GetCreated=int(*)(void**,int,int*);
using Initialize=unsigned long(*)() noexcept;
using Current=void*(*)() noexcept;
using Bind=unsigned long(*)(void*) noexcept;
struct Context { HANDLE ready; Current current; Bind bind; std::atomic<unsigned> failures{0}; };
void check(bool ok,const char* name){if(!ok){std::fprintf(stderr,"FAIL %s Win32=%lu\n",name,GetLastError());std::exit(1);}}
DWORD WINAPI Worker(void* opaque) {
    auto& state=*static_cast<Context*>(opaque);
    if(WaitForSingleObject(state.ready,30000)!=WAIT_OBJECT_0){++state.failures;return 1;}
    auto* teb=NtCurrentTeb();int identity=1;
    SetLastError(0x1942);
    if(state.current()!=nullptr || GetLastError()!=0x1942 || state.bind(&identity)!=0){++state.failures;return 1;}
    for(unsigned i=0;i<1000;++i){
        SetLastError(0x1942);
        if(state.current()!=&identity || GetLastError()!=0x1942 || NtCurrentTeb()!=teb)++state.failures;
        SwitchToThread();
    }
    if(state.bind(nullptr)!=0 || state.current()!=nullptr)++state.failures;
    return 0;
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2)return 64;
    // Existing threads exercise static PE TLS admitted by a late-loaded ART DLL.
    Context state{CreateEventW(nullptr,TRUE,FALSE,nullptr),nullptr,nullptr};
    check(state.ready!=nullptr,"create readiness event");HANDLE workers[8]{};
    for(auto& thread:workers){thread=CreateThread(nullptr,0,Worker,&state,0,nullptr);check(thread!=nullptr,"create pre-load worker");}
    auto* module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    check(module!=nullptr,"load original Windows ART image");
    auto created=reinterpret_cast<GetCreated>(GetProcAddress(module,"JNI_GetCreatedJavaVMs"));
    check(created && GetProcAddress(module,"JNI_CreateJavaVM") && GetProcAddress(module,"JNI_GetDefaultJavaVMInitArgs"),"original JNI invocation exports");
    int count=-1;void* vm=nullptr;
    check(created(&vm,1,&count)==0 && count==0 && vm==nullptr,"real ART reports no VM before startup");
    auto initialize=reinterpret_cast<Initialize>(GetProcAddress(module,"_ZN3art7windows19InitializeThreadTlsEv"));
    state.current=reinterpret_cast<Current>(GetProcAddress(module,"_ZN3art7windows16CurrentArtThreadEv"));
    state.bind=reinterpret_cast<Bind>(GetProcAddress(module,"_ZN3art7windows19SetCurrentArtThreadEPv"));
    check(initialize && state.current && state.bind,"native ART TLS bindings");
    check(state.current()==nullptr && initialize()==0,"initialize late-loaded native ART TLS");
    check(SetEvent(state.ready)!=0,"release pre-existing workers");
    check(WaitForMultipleObjects(8,workers,TRUE,30000)==WAIT_OBJECT_0,"join DLL TLS workers");
    for(auto thread:workers){DWORD status=1;check(GetExitCodeThread(thread,&status) && status==0,"worker exit");CloseHandle(thread);}
    check(state.failures.load()==0 && state.current()==nullptr,"late DLL TLS isolation");
    CloseHandle(state.ready);
    std::puts("{\"passed\":true,\"original_art_dll_loaded\":true,\"preexisting_tls_workers\":8,"
              "\"tls_checks\":8000,\"art_vm_created\":false,\"java_executed\":false}");
}
