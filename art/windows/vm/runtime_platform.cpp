#include "runtime_platform.h"
#include <windows.h>
#include <atomic>

namespace {
INIT_ONCE initialized=INIT_ONCE_STATIC_INIT;
std::atomic<bool> aborting{false};
std::atomic<LPTOP_LEVEL_EXCEPTION_FILTER> previous{nullptr};
static_assert(decltype(aborting)::is_always_lock_free && decltype(previous)::is_always_lock_free);
char* hex(char* target,unsigned long long value,unsigned digits) noexcept {
    constexpr char alphabet[]="0123456789abcdef";
    for(unsigned index=digits;index!=0;--index)*target++=alphabet[(value>>((index-1)*4))&15];
    return target;
}
LONG WINAPI Unhandled(EXCEPTION_POINTERS* info) {
    // Unexpected native crashes are diagnostics, never managed exception recovery.
    // No heap allocation, ART locks, formatting runtime or emulated TLS here.
    char text[160]{};char* cursor=text;
    auto append=[&](const char* message){while(*message)*cursor++=*message++;};
    append("ANDRODOS_ART_CRASH code=0x");cursor=hex(cursor,info->ExceptionRecord->ExceptionCode,8);
    append(" pc=0x");cursor=hex(cursor,info->ContextRecord->Rip,16);
    append(" sp=0x");cursor=hex(cursor,info->ContextRecord->Rsp,16);
    append(aborting.load() ? " abort=1\n" : " abort=0\n");
    DWORD written=0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE),text,static_cast<DWORD>(cursor-text),&written,nullptr);
    OutputDebugStringA(text);
    auto parent=previous.load();
    return parent && parent!=Unhandled ? parent(info) : EXCEPTION_CONTINUE_SEARCH;
}
BOOL CALLBACK Initialize(INIT_ONCE*,void*,void**) {
    HMODULE module=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                          reinterpret_cast<LPCWSTR>(&Unhandled),&module))return FALSE;
    previous.store(SetUnhandledExceptionFilter(Unhandled));
    return TRUE;
}
}
namespace art::windows {
unsigned long InitializeCrashDiagnostics() noexcept {
    return InitOnceExecuteOnce(&initialized,Initialize,nullptr,nullptr) ? ERROR_SUCCESS : GetLastError();
}
void FlagCrashAbort() noexcept {aborting.store(true);}
}
