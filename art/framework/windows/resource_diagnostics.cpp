// Native fault observation only: never handles, resumes or reclassifies a fault.
#include <windows.h>
#include <atomic>
#include <cstdint>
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
LONG CALLBACK observe(EXCEPTION_POINTERS* error) {
    if(error->ExceptionRecord->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION)return EXCEPTION_CONTINUE_SEARCH;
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
