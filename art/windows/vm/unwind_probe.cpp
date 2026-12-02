#include "unwind_platform.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {
void check(bool value,const char* name) {
    if(!value){std::fprintf(stderr,"FAIL %s\n",name);std::exit(1);}
}
}
int main() {
    art::windows::StackUnwinder unwinder;
    std::ostringstream output;
    output<<std::oct;const auto original=output.flags();
    const auto count=unwinder.Dump(output,GetCurrentThreadId(),"test: ",nullptr,false);
    check(count>0 && output.str().find(".exe+0x")!=std::string::npos,"actual current-thread PE frames");
    check(output.flags()==original,"preserve stream flags");
    output.str("");output.clear();
    check(unwinder.Dump(output,GetCurrentThreadId()^0x80000000UL,"",nullptr,false)==0 &&
          output.str().find("remote thread")!=std::string::npos,"report remote unwinding unavailable");
    CONTEXT context{};RtlCaptureContext(&context);
    output.str("");output.clear();
    check(unwinder.Dump(output,GetCurrentThreadId(),"",&context,false)==0 &&
          output.str().find("context unwinding unavailable")!=std::string::npos,"report context unwinding unavailable");
    output.str("");output.clear();
    art::windows::DumpOsDescription(output);
    check(output.str().find("Windows 10.")!=std::string::npos && output.str().find("native architecture 9")!=std::string::npos,
          "native Windows version and x64 identity");
    std::printf("{\"passed\":true,\"native_pe_frames\":%u,\"remote_unwind_supported\":false,"
                "\"context_unwind_supported\":false,\"managed_unwind_supported\":false,"
                "\"art_vm_created\":false,\"java_executed\":false}\n",count);
}
