#include "unwind_platform.h"
#include <windows.h>
#include <iomanip>
#include <ostream>

namespace art::windows {
void DumpOsDescription(std::ostream& out) {
    const auto flags=out.flags();
    out<<std::dec;
    using VersionQuery = LONG (WINAPI*)(OSVERSIONINFOW*);
    const auto query=reinterpret_cast<VersionQuery>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));
    OSVERSIONINFOW version{};version.dwOSVersionInfoSize=sizeof(version);
    SYSTEM_INFO system{};GetNativeSystemInfo(&system);
    out<<"Windows ";
    if(query && query(&version)==0)out<<version.dwMajorVersion<<"."<<version.dwMinorVersion<<"."<<version.dwBuildNumber;
    else out<<"(version unavailable)";
    out<<" (native architecture "<<system.wProcessorArchitecture<<")";
    out.flags(flags);
}
unsigned StackUnwinder::Dump(std::ostream& out,unsigned long tid,const char* prefix,
                            const void* native_context,bool skip_frames) const {
    const char* lead=prefix ? prefix : "";
    const auto flags=out.flags();
    out<<std::dec;
    if(native_context!=nullptr) {
        const auto* context=static_cast<const CONTEXT*>(native_context);
        out<<lead<<"Windows exception pc=0x"<<std::hex<<context->Rip<<" sp=0x"<<context->Rsp<<std::dec
           <<" (context unwinding unavailable)\n";
        out.flags(flags);return 0;
    }
    if(tid!=GetCurrentThreadId()) {
        out<<lead<<"Windows native stack unavailable for remote thread "<<tid<<"\n";
        out.flags(flags);return 0;
    }
    void* frames[64]{};
    const auto count=CaptureStackBackTrace(skip_frames ? 1 : 0,64,frames,nullptr);
    unsigned shown=0;
    for(unsigned i=0;i<count;++i) {
        HMODULE module=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                              reinterpret_cast<LPCWSTR>(frames[i]),&module)) {
            out<<lead<<"pc=0x"<<std::hex<<reinterpret_cast<uintptr_t>(frames[i])<<std::dec
               <<" (not a loaded PE image; managed unwind unavailable)\n";
            break;
        }
        char name[32768]{};
        const DWORD length=GetModuleFileNameA(module,name,sizeof(name));
        std::string path=length && length<sizeof(name) ? std::string(name,length) : "<PE image>";
        const auto slash=path.find_last_of("/\\");const auto leaf=path.substr(slash==std::string::npos ? 0 : slash+1);
        bool skip=false;
        for(const auto& candidate:skip_names_)skip |= leaf==candidate;
        for(const auto& suffix:skip_suffixes_)skip |= leaf.ends_with(suffix);
        const auto base=reinterpret_cast<uintptr_t>(module);
        FreeLibrary(module);
        if(skip)continue;
        out<<lead<<"#"<<shown++<<" pc=0x"<<std::hex<<reinterpret_cast<uintptr_t>(frames[i])
           <<" "<<path<<"+0x"<<(reinterpret_cast<uintptr_t>(frames[i])-base)<<std::dec<<"\n";
    }
    if(count==0)out<<lead<<"Windows returned no native frames\n";
    out.flags(flags);return shown;
}
}
