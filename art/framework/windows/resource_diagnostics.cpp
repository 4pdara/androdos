// Native fault observation only: never handles, resumes or reclassifies a fault.
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
namespace {
std::atomic<bool> installed{false};
char* append(char* out,const char* text){while(*text)*out++=*text++;return out;}
char* hex(char* out,uint64_t value){constexpr char digits[]="0123456789abcdef";out=append(out,"0x");for(int shift=60;shift>=0;shift-=4)*out++=digits[(value>>shift)&15];return out;}
void write(const char* begin,const char* end){DWORD written=0;WriteFile(GetStdHandle(STD_ERROR_HANDLE),begin,static_cast<DWORD>(end-begin),&written,nullptr);}
void location(const char* label,uint64_t pc) {
    char line[512]{};char* cursor=append(line,label);cursor=append(cursor," pc=");cursor=hex(cursor,pc);
    MEMORY_BASIC_INFORMATION memory{};
    if(VirtualQuery(reinterpret_cast<const void*>(pc),&memory,sizeof(memory))==sizeof(memory) && memory.Type==MEM_IMAGE) {
        cursor=append(cursor," rva=");cursor=hex(cursor,pc-reinterpret_cast<uint64_t>(memory.AllocationBase));
        wchar_t name[512]{};auto count=GetModuleFileNameW(static_cast<HMODULE>(memory.AllocationBase),name,512);
        if(count && count<512){const wchar_t* leaf=name;for(auto c=name;*c;++c)if(*c==L'\\')leaf=c+1;
            cursor=append(cursor," module=");for(unsigned i=0;leaf[i] && i<100;++i)*cursor++=leaf[i]<128?static_cast<char>(leaf[i]):'?';}
    }
    *cursor++='\n';write(line,cursor);
}
// ART's implicit null check (compiled code reads or writes through a null reference;
// art/runtime/fault_handler.cc NullPointerHandler): a read below the first
// page from executable code outside every loaded module (region mapped or
// private), as the boot image's
// compiled code (mapped from its .oat) or the JIT code cache. ART turns it
// into a NullPointerException that Java code catches like any other. These
// are named as what they are and printed on one line. Every other fault keeps
// the full report below; one that ART does not handle still reaches the
// engine's fatal record (ANDRODOS_ENGINE_FAULT), so nothing is hidden.
bool implicit_null_check(EXCEPTION_POINTERS* error,const char*& region) {
    const auto* record=error->ExceptionRecord;
    if(record->NumberParameters<2 || record->ExceptionInformation[0]==8 /* execute (DEP) */ || record->ExceptionInformation[1]>=4096)return false;
    MEMORY_BASIC_INFORMATION memory{};
    if(VirtualQuery(reinterpret_cast<const void*>(error->ContextRecord->Rip),&memory,sizeof(memory))!=sizeof(memory))return false;
    const bool executable=memory.Protect==PAGE_EXECUTE_READ || memory.Protect==PAGE_EXECUTE || memory.Protect==PAGE_EXECUTE_READWRITE;
    if(memory.State!=MEM_COMMIT || !executable || memory.Type==MEM_IMAGE)return false;
    region=memory.Type==MEM_MAPPED?"mapped":"private";
    return true;
}
LONG CALLBACK observe(EXCEPTION_POINTERS* error) {
    if(error->ExceptionRecord->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION)return EXCEPTION_CONTINUE_SEARCH;
    const char* region=nullptr;
    if(implicit_null_check(error,region)) {
        char line[200]{};char* cursor=append(line,"ANDRODOS_IMPLICIT_NULL_CHECK pc=");cursor=hex(cursor,error->ContextRecord->Rip);
        cursor=append(cursor," fault_address=");cursor=hex(cursor,error->ExceptionRecord->ExceptionInformation[1]);
        cursor=append(cursor," region=");cursor=append(cursor,region);cursor=append(cursor," handler=art-null-pointer\n");
        // The line whole, as every other standard-error writer's (os_bootstrap.cpp). Compiled Java code faulted here, so this
        // thread is in no writer. A fault of native code (below) may be inside one, and takes no lock.
        _lock_file(stderr);write(line,cursor);_unlock_file(stderr);
        return EXCEPTION_CONTINUE_SEARCH;
    }
    location("ANDRODOS_RESOURCE_NATIVE_FAULT",error->ContextRecord->Rip);
    const uint64_t values[]={error->ContextRecord->Rcx,error->ContextRecord->Rdx,error->ContextRecord->R8,error->ContextRecord->R9,error->ContextRecord->Rdi,error->ContextRecord->Rsi,error->ContextRecord->Rsp,error->ExceptionRecord->NumberParameters>1?error->ExceptionRecord->ExceptionInformation[1]:0};
    const char* names[]={"rcx","rdx","r8","r9","rdi","rsi","rsp","fault_address"};
    for(unsigned i=0;i<8;++i){char line[80]{};auto cursor=append(line,names[i]);*cursor++='=';cursor=hex(cursor,values[i]);*cursor++='\n';write(line,cursor);}
    uint64_t stack[64]{};SIZE_T received=0;
    if(ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(error->ContextRecord->Rsp),stack,sizeof(stack),&received)) {
        for(size_t i=0;i<received/sizeof(stack[0]);++i){MEMORY_BASIC_INFORMATION memory{};
            if(VirtualQuery(reinterpret_cast<const void*>(stack[i]),&memory,sizeof(memory))==sizeof(memory) && memory.Type==MEM_IMAGE && (memory.Protect==PAGE_EXECUTE_READ || memory.Protect==PAGE_EXECUTE))location("ANDRODOS_RESOURCE_STACK_CANDIDATE",stack[i]);}
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
}
bool AndroDosInstallResourceDiagnostics() {
    if(installed.load())return true;
    if(!AddVectoredExceptionHandler(1,observe))return false;
    installed.store(true);return true;
}
