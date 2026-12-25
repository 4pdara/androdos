#include "../../art/windows/sites/site_lists.hpp"
#include "sandbox.hpp"
#include "elf.hpp"
#include "image.hpp"
#include "runtime.hpp"
#include "native_activity.hpp"
#include <userenv.h>
#include <sddl.h>
#include <aclapi.h>
#include <bcrypt.h>
#include <psapi.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <future>
#include <thread>
#include <set>
#include <exception>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <tuple>
#include <vector>
#include "webview_job.h"
#include "windows_roots.h"
#include "apk_libraries.h"
#include "app_memory.h"
#include "background.h"
#include "broker_pointer.h"
#include "bluetooth.h"
#include "camera.h"
#include "device_access.h"
#include "desktop_request.h"
#include "location.h"
#include "file_pick.h"
#include "microphone.h"
#include "shared_runtime.h"
#include "system_host.h"


// TEMPORARY (removed after the run): which field has the focus and which one the input serves.
namespace focus_diagnosis {
using Fn=void*;
template<class R,class... A> R call(void* env,int index,A... a){return reinterpret_cast<R(*)(void*,A...)>((*reinterpret_cast<Fn**>(env))[index])(env,a...);}
template<class R,class... A> R callv(void* env,int index,void* o,void* m,A... a){return reinterpret_cast<R(*)(void*,void*,void*,...)>((*reinterpret_cast<Fn**>(env))[index])(env,o,m,a...);}
bool bad(void* e){if(call<unsigned char>(e,228)){call<void>(e,16);call<void>(e,17);return true;}return false;}
void watch() {
    HMODULE modules[512];DWORD need=0;int(*created)(void**,int,int*)=nullptr;void* vm=nullptr;int count=0;
    for(int i=0;i<600 && !vm;++i) {
        Sleep(200);
        if(!created && K32EnumProcessModules(GetCurrentProcess(),modules,sizeof modules,&need))
            for(DWORD k=0;k<need/sizeof(HMODULE) && k<512 && !created;++k)created=reinterpret_cast<int(*)(void**,int,int*)>(reinterpret_cast<void*>(GetProcAddress(modules[k],"JNI_GetCreatedJavaVMs")));
        if(created && (created(&vm,1,&count)!=0 || !count))vm=nullptr;
    }
    if(!vm){std::fputs("ANDRODOS_FOCUS no vm\n",stderr);return;}
    Sleep(4000);
    bool logs=false;std::string last;
    for(int i=0;i<1200;++i) {
        Sleep(150);
        void* e=nullptr;struct{int version;const char* name;void* group;}args{0x00010006,"FocusDiagnosis",nullptr};
        if(reinterpret_cast<int(*)(void*,void**,void*)>((*reinterpret_cast<Fn**>(vm))[7])(vm,&e,&args)!=0 || !e)return;
        [&]{
            auto* thread=call<void*>(e,6,"android/app/ActivityThread");if(bad(e) || !thread)return;
            auto* current=call<void*>(e,113,thread,"currentApplication","()Landroid/app/Application;");if(bad(e) || !current)return;
            auto* app=callv<void*>(e,114,thread,current);if(bad(e) || !app)return;
            auto* context=call<void*>(e,6,"android/content/Context");
            if(!logs) {
                auto* loader=callv<void*>(e,34,app,call<void*>(e,33,context,"getClassLoader","()Ljava/lang/ClassLoader;"));if(bad(e) || !loader)return;
                auto* type=call<void*>(e,6,"java/lang/ClassLoader");
                auto* flags=callv<void*>(e,34,loader,call<void*>(e,33,type,"loadClass","(Ljava/lang/String;)Ljava/lang/Class;"),call<void*>(e,167,"ct0"));
                if(!bad(e) && flags){auto* f=call<void*>(e,144,flags,"a","Z");if(!bad(e) && f){call<void>(e,155,flags,f,static_cast<unsigned char>(1));std::fputs("ANDRODOS_FOCUS logs on\n",stderr);}}
                logs=true;
            }
            auto* type=call<void*>(e,6,"android/view/inputmethod/InputMethodManager");
            auto* imm=callv<void*>(e,34,app,call<void*>(e,33,context,"getSystemService","(Ljava/lang/Class;)Ljava/lang/Object;"),type);if(bad(e) || !imm)return;
            auto* view=call<void*>(e,6,"android/view/View");auto* text=call<void*>(e,6,"android/widget/TextView");
            const auto get=[&](const char* n,const char* t)->void*{auto* f=call<void*>(e,94,type,n,t);if(bad(e) || !f)return nullptr;return call<void*>(e,95,imm,f);};
            const auto tell=[&](void* v)->std::string {
                if(!v)return "null";
                std::string out;char b[128];
                auto* hash=call<void*>(e,113,call<void*>(e,6,"java/lang/System"),"identityHashCode","(Ljava/lang/Object;)I");
                std::snprintf(b,sizeof b,"%x",callv<int>(e,129,call<void*>(e,6,"java/lang/System"),hash,v));out=b;
                const auto flag=[&](const char* n){auto r=callv<unsigned char>(e,37,v,call<void*>(e,33,view,n,"()Z"));if(bad(e))r=9;out+=std::string(" ")+n+"="+std::to_string(r);};
                flag("isFocused");flag("hasWindowFocus");flag("isTemporarilyDetached");flag("isInTouchMode");flag("hasImeFocus");
                if(call<unsigned char>(e,32,v,text)){
                    std::snprintf(b,sizeof b," length=%d start=%d end=%d",callv<int>(e,49,v,call<void*>(e,33,text,"length","()I")),callv<int>(e,49,v,call<void*>(e,33,text,"getSelectionStart","()I")),callv<int>(e,49,v,call<void*>(e,33,text,"getSelectionEnd","()I")));bad(e);out+=b;}
                return out;
            };
            auto* served=get("mServedView","Landroid/view/View;");auto* next=get("mNextServedView","Landroid/view/View;");auto* root=get("mCurRootView","Landroid/view/ViewRootImpl;");
            void* focus=nullptr;
            if(root){auto* top=callv<void*>(e,34,root,call<void*>(e,33,call<void*>(e,31,root),"getView","()Landroid/view/View;"));if(!bad(e) && top)focus=callv<void*>(e,34,top,call<void*>(e,33,view,"findFocus","()Landroid/view/View;"));bad(e);}
            auto now="served=["+tell(served)+"] next=["+tell(next)+"] focus=["+tell(focus)+"]";
            if(now!=last){last=now;std::fprintf(stderr,"ANDRODOS_FOCUS %llu %s\n",static_cast<unsigned long long>(GetTickCount64()),now.c_str());std::fflush(stderr);}
        }();
        reinterpret_cast<int(*)(void*)>((*reinterpret_cast<Fn**>(vm))[5])(vm);
    }
}
}  // namespace focus_diagnosis
namespace fs = std::filesystem;
namespace androdos {
static void require(bool ok, const char* operation) {
    if (!ok) throw std::runtime_error(std::string(operation) + ": Windows error " + std::to_string(GetLastError()));
}
std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (n <= 0) throw std::runtime_error("Invalid UTF-8 path");
    std::wstring value(static_cast<size_t>(n), L'\0');
    require(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), value.data(), n) == n, "UTF-8 conversion");
    return value;
}
std::string narrow(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) throw std::runtime_error("Invalid UTF-16 path");
    std::string value(static_cast<size_t>(n), '\0');
    require(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), value.data(), n, nullptr, nullptr) == n, "UTF-16 conversion");
    return value;
}
std::wstring executable_path() {
    std::wstring value(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, value.data(), static_cast<DWORD>(value.size()));
    require(n > 0 && n < value.size(), "GetModuleFileName"); value.resize(n); return value;
}
static std::wstring sid_text(PSID sid) {
    LPWSTR text = nullptr;
    require(ConvertSidToStringSidW(sid, &text) != FALSE, "ConvertSidToStringSid");
    std::wstring result(text); LocalFree(text); return result;
}
static std::vector<uint8_t> token_info(HANDLE token, TOKEN_INFORMATION_CLASS kind) {
    DWORD n = 0; GetTokenInformation(token, kind, nullptr, 0, &n);
    require(n > 0, "GetTokenInformation size");
    std::vector<uint8_t> data(n);
    require(GetTokenInformation(token, kind, data.data(), n, &n) != FALSE, "GetTokenInformation");
    return data;
}
std::wstring process_sid(HANDLE process) {
    HANDLE raw = nullptr;
    require(OpenProcessToken(process, TOKEN_QUERY, &raw) != FALSE, "OpenProcessToken"); Handle token(raw);
    auto data = token_info(token.get(), TokenAppContainerSid);
    const auto sid = reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION*>(data.data())->TokenAppContainer;
    return sid ? sid_text(sid) : L"";
}
static std::wstring user_sid() {
    HANDLE raw = nullptr;
    require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw) != FALSE, "OpenProcessToken user"); Handle token(raw);
    auto data = token_info(token.get(), TokenUser);
    return sid_text(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid);
}
static std::wstring random_id() {
    std::array<UCHAR, 16> bytes{};
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw std::runtime_error("System random generator failed");
    std::wstring text;
    for (const auto byte : bytes) { text += L"0123456789abcdef"[byte >> 4]; text += L"0123456789abcdef"[byte & 15]; }
    return text;
}
class Profile {
public:
    const std::wstring name = L"AndroDos.Test." + random_id();
    PSID sid = nullptr;
    bool deleted = false;
    Profile() {
        const auto status = CreateAppContainerProfile(name.c_str(), L"AndroDos engine test", L"Disposable native engine test", nullptr, 0, &sid);
        if (FAILED(status)) throw std::runtime_error("CreateAppContainerProfile failed: " + std::to_string(static_cast<unsigned long>(status)));
    }
    // run-app: the app's own profile, created on its first run and kept. Its
    // SID is derived from the name, so it is the same in every run and after a
    // Windows restart, and the app's data directory stays its own.
    struct Persistent {};
    bool created = false;
    // The app was granted network access (Android's INTERNET permission,
    // decided by the installer): the process gets the internetClient
    // and privateNetworkClientServer capabilities, without which Windows blocks its outbound connections.
    bool internet = false;
    // `system`: a system app's (art/framework/SYSTEM-APPS.md), never an app's.
    Profile(Persistent, const std::wstring& app_id, bool system = false)
        : name((system ? L"AndroDos.System." : L"AndroDos.App.") + app_id), deleted(true) {
        auto status = CreateAppContainerProfile(name.c_str(), (L"AndroDos " + app_id).c_str(),
            system ? L"AndroDos system app" : L"AndroDos app", nullptr, 0, &sid);
        if (status == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) status = DeriveAppContainerSidFromAppContainerName(name.c_str(), &sid);
        else created = SUCCEEDED(status);
        if (FAILED(status)) throw std::runtime_error("App AppContainer profile failed: " + std::to_string(static_cast<unsigned long>(status)));
    }
    ~Profile() { if (!deleted) DeleteAppContainerProfile(name.c_str()); if (sid) FreeSid(sid); }
    Profile(const Profile&) = delete;
    void remove() {
        if (FAILED(DeleteAppContainerProfile(name.c_str()))) throw std::runtime_error("Cannot remove AppContainer profile");
        deleted = true;
    }
};
extern "C" int64_t host_read_file(const char* path, char* buffer, uint64_t capacity) {
    if (!path || !buffer || capacity == 0 || capacity > 4096) return -ERROR_INVALID_PARAMETER;
    const auto name = widen(path);
    Handle file(CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return -static_cast<int64_t>(GetLastError());
    DWORD n = 0;
    if (!ReadFile(file.get(), buffer, static_cast<DWORD>(capacity), &n, nullptr)) return -static_cast<int64_t>(GetLastError());
    return n;
}
extern "C" int64_t host_write_file(const char* path, const char* buffer, uint64_t size) {
    if (!path || !buffer || size > 4096) return -ERROR_INVALID_PARAMETER;
    const auto name = widen(path);
    Handle file(CreateFileW(name.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return -static_cast<int64_t>(GetLastError());
    DWORD n = 0;
    if (!WriteFile(file.get(), buffer, static_cast<DWORD>(size), &n, nullptr)) return -static_cast<int64_t>(GetLastError());
    return n;
}
#if defined(ANDRODOS_ARM64)
static uint64_t invoke_guest(void* entry, const ProbeApi* api, ProbeResult* result) {
    // This integer/pointer-only probe uses the shared AArch64 calling subset.
    // It makes no claim about general JNI, variadic or floating-point calls.
    return reinterpret_cast<uint64_t (*)(const ProbeApi*, ProbeResult*)>(entry)(api, result);
}
static constexpr auto guest_read_file = host_read_file;
static constexpr auto guest_write_file = host_write_file;
#else
extern "C" uint64_t invoke_guest(void*, const ProbeApi*, ProbeResult*);
extern "C" int64_t guest_read_file(const char*, char*, uint64_t);
extern "C" int64_t guest_write_file(const char*, const char*, uint64_t);
#endif
void invoke_initializer(void* entry) {
#if defined(ANDRODOS_ARM64)
    reinterpret_cast<void (*)()>(entry)();
#else
    (void)invoke_guest(entry, nullptr, nullptr);
#endif
}
uint64_t invoke_thread(void* entry, uint64_t argument) {
#if defined(ANDRODOS_ARM64)
    return reinterpret_cast<uint64_t (*)(uint64_t)>(entry)(argument);
#else
    return invoke_guest(entry, reinterpret_cast<const ProbeApi*>(argument), nullptr);
#endif
}
static void tls_thread_probe(Image& image, ChildReport& report) {
    auto* domain = image.tls_domain();
    report.tls_modules = domain ? domain->modules() : 0;
    report.tls_relocations = image.tls_relocations;
    if (report.tls_modules == 0 || image.resource_probe || image.aosp_probe || image.sync_probe || image.thread_probe) return;
    if (!image.tls_probe || !image.tls_snapshot) throw ElfError("TLS self-test requires TLS probe exports");
    const auto before = invoke_guest(image.tls_snapshot, nullptr, nullptr);
    std::barrier gate(4);
    std::array<ProbeResult, 3> results{};
    std::array<uint64_t, 3> magic{};
    std::array<std::exception_ptr, 3> errors{};
    std::array<std::thread, 3> workers;
    size_t started = 0;
    std::exception_ptr creation_error;
    try {
        for (; started < workers.size(); ++started) {
            const size_t index = started;
            workers[index] = std::thread([&, index] {
                try {
                    TlsBinding binding(*domain);
                    gate.arrive_and_wait();
                    magic[index] = invoke_guest(image.tls_probe, nullptr, &results[index]);
                    // Hold all contexts alive together: pointer uniqueness must
                    // not pass merely because tests ran serially and freed TLS.
                    gate.arrive_and_wait();
                } catch (...) { errors[index] = std::current_exception(); gate.arrive_and_drop(); }
            });
        }
    } catch (...) {
        creation_error = std::current_exception();
        for (size_t i = started; i < workers.size(); ++i) gate.arrive_and_drop();
    }
    gate.arrive_and_wait();
    report.tls_contexts = domain->live_bindings();
    gate.arrive_and_wait();
    for (size_t i = 0; i < started; ++i) workers[i].join();
    if (creation_error) std::rethrow_exception(creation_error);
    for (const auto& error : errors) if (error) std::rethrow_exception(error);
    std::set<uint64_t> addresses{report.result.tls_address, report.result.tls_import_address};
    bool passed = report.tls_contexts == 4 && domain->live_bindings() == 1 &&
        before == report.result.tls_final && invoke_guest(image.tls_snapshot, nullptr, nullptr) == before;
    for (size_t i = 0; i < workers.size(); ++i) {
        const auto& result = results[i];
        passed &= magic[i] == ANDRODOS_PROBE_MAGIC && result.tls_canary == 1 && result.tls_zero == 0 &&
            result.tls_initial == results[0].tls_initial && result.tls_initial != report.result.tls_initial &&
            result.tls_final == results[0].tls_final && result.tls_address != 0 && result.tls_import_address != 0 &&
            addresses.insert(result.tls_address).second && addresses.insert(result.tls_import_address).second;
    }
    report.tls_workers = workers.size(); report.tls_isolation = passed ? 1 : 0;
    report.tls_worker_initial = results[0].tls_initial; report.tls_worker_final = results[0].tls_final;
}
static std::wstring option(int argc, wchar_t** argv, const wchar_t* key, bool needed = true) {
    for (int i = 2; i + 1 < argc; ++i) if (std::wcscmp(argv[i], key) == 0) return argv[i + 1];
    if (!needed) return {};
    throw std::runtime_error("Missing internal engine argument");
}
static bool unlisted_canary_handle(HANDLE handle) noexcept {
    // Strict handle checking may raise STATUS_INVALID_HANDLE instead of
    // returning an error for the deliberately omitted handle. Treat exactly
    // that exception as the expected negative result, not as a guest crash.
    wchar_t name[32768]{};
    DWORD n = 0;
    __try { n = GetFinalPathNameByHandleW(handle, name, 32768, FILE_NAME_NORMALIZED); }
    __except (GetExceptionCode() == 0xc0000008u ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) { return false; }
    constexpr wchar_t suffix[] = L"host-canary.txt";
    constexpr size_t length = sizeof(suffix) / sizeof(wchar_t) - 1;
    return n >= length && n < 32768 && std::wcscmp(name + n - length, suffix) == 0;
}
#if !defined(ANDRODOS_ARM64)
static char* crash_hex(char* output, uint64_t value) noexcept {
    for (unsigned digit = 16; digit != 0; --digit) *output++ = "0123456789abcdef"[(value >> ((digit - 1) * 4)) & 15];
    return output;
}
static char* crash_text(char* output, const char* text) noexcept {
    while (*text) *output++ = *text++;
    return output;
}
static void crash_write(const char* begin, const char* end) noexcept {
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), begin, static_cast<DWORD>(end - begin), &written, nullptr);
}
// The runtime's names for code of the app's own libraries, which Windows does
// not know as modules (AndroDosArtVmCodeName), once the runtime is loaded.
using CodeName = int (*)(uint64_t, char*, size_t);
static std::atomic<CodeName> code_name{nullptr};
static bool app_code(uint64_t pc, char* name, size_t size) noexcept {
    const auto ask = code_name.load();
    return ask != nullptr && ask(pc, name, size) != 0;
}
static void crash_location(const char* label, uint64_t pc) noexcept {
    char line[512]{}; char* cursor = crash_text(line, label);
    cursor = crash_text(cursor, " pc="); cursor = crash_hex(cursor, pc);
    char library[160]{};
    if (app_code(pc, library, sizeof(library))) { cursor = crash_text(cursor, " library="); cursor = crash_text(cursor, library); }
    MEMORY_BASIC_INFORMATION memory{};
    if (VirtualQuery(reinterpret_cast<const void*>(pc), &memory, sizeof(memory)) == sizeof(memory) && memory.Type == MEM_IMAGE) {
        cursor = crash_text(cursor, " base="); cursor = crash_hex(cursor, reinterpret_cast<uint64_t>(memory.AllocationBase));
        cursor = crash_text(cursor, " rva="); cursor = crash_hex(cursor, pc - reinterpret_cast<uint64_t>(memory.AllocationBase));
        wchar_t name[512]{};
        const auto count = GetModuleFileNameW(static_cast<HMODULE>(memory.AllocationBase), name, 512);
        if (count > 0 && count < 512) {
            const wchar_t* leaf = name;
            for (const auto* c = name; *c; ++c) if (*c == L'\\') leaf = c + 1;
            cursor = crash_text(cursor, " module=");
            for (unsigned i = 0; leaf[i] && i < 120; ++i) *cursor++ = leaf[i] < 128 ? static_cast<char>(leaf[i]) : '?';
        }
    }
    *cursor++ = '\n'; crash_write(line, cursor);
}
static LONG WINAPI art_java_crash(EXCEPTION_POINTERS* error) noexcept {
    // Terminal diagnostics only. Never claim or resume a managed exception.
    crash_location("ANDRODOS_ENGINE_CRASH", error->ContextRecord->Rip);
    const uint64_t values[] = {error->ContextRecord->Rax, error->ContextRecord->Rbx, error->ContextRecord->Rcx,
        error->ContextRecord->Rdx, error->ContextRecord->Rsi, error->ContextRecord->Rdi, error->ContextRecord->Rbp,
        error->ContextRecord->Rsp, error->ContextRecord->R8, error->ContextRecord->R9,
        error->ExceptionRecord->NumberParameters > 1 ? error->ExceptionRecord->ExceptionInformation[1] : 0};
    const char* names[] = {"rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rsp", "r8", "r9", "fault_address"};
    for (unsigned index = 0; index < sizeof(values) / sizeof(values[0]); ++index) {
        char line[80]{}; auto* cursor = crash_text(line, names[index]); *cursor++ = '=';
        cursor = crash_hex(cursor, values[index]); *cursor++ = '\n'; crash_write(line, cursor);
    }
    // The call chain from here (the dispatcher, then the faulting frames;
    // PE frames unwind through their .pdata, ELF frames end the walk).
    void* frames[48]{};
    const USHORT depth = RtlCaptureStackBackTrace(0, 48, frames, nullptr);
    for (USHORT index = 0; index < depth; ++index)
        crash_location("ANDRODOS_BACKTRACE", reinterpret_cast<uint64_t>(frames[index]));
    uint64_t stack[64]{}; SIZE_T copied = 0;
    if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(error->ContextRecord->Rsp), stack, sizeof(stack), &copied)) {
        for (size_t index = 0; index < copied / sizeof(stack[0]); ++index) {
            MEMORY_BASIC_INFORMATION memory{};
            char library[160]{};
            if (VirtualQuery(reinterpret_cast<const void*>(stack[index]), &memory, sizeof(memory)) == sizeof(memory) &&
                (memory.Protect == PAGE_EXECUTE_READ || memory.Protect == PAGE_EXECUTE || memory.Protect == PAGE_EXECUTE_READWRITE) &&
                (memory.Type == MEM_IMAGE || app_code(stack[index], library, sizeof(library))))
                crash_location("ANDRODOS_STACK_CANDIDATE", stack[index]);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
// Last vectored handler (after ART's fault handler). Windows calls the
// unhandled-exception filter only if its frame walk reaches the thread's top
// frame; ART's SysV-ABI trampolines carry no Win64 unwind data, so a fault
// under them ends the process with no record. A fault still unhandled here is
// fatal: print the same diagnostics once and let dispatch continue.
static LONG CALLBACK art_java_fault_record(EXCEPTION_POINTERS* error) noexcept {
    static volatile LONG printed = 0;
    const auto code = error->ExceptionRecord->ExceptionCode;
    // Faults, and the heap's and the C runtime's fatal reports (heap
    // corruption, fail-fast), which never reach the unhandled filter.
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_PRIV_INSTRUCTION && code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
        code != 0xC0000008u /* STATUS_INVALID_HANDLE: strict handle checks */ &&
        code != 0xC0000374u /* STATUS_HEAP_CORRUPTION */ && code != 0xC0000409u /* STATUS_STACK_BUFFER_OVERRUN */)
        return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedExchange(&printed, 1) != 0) return EXCEPTION_CONTINUE_SEARCH;
    char line[64]{}; auto* cursor = crash_text(line, "ANDRODOS_ENGINE_FAULT code=");
    cursor = crash_hex(cursor, code); *cursor++ = '\n'; crash_write(line, cursor);
    art_java_crash(error);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

int internal_child(int argc, wchar_t** argv, bool guest) {
    return internal_child(argc, argv, guest, false);
}
// The child report is written once: at the end of the run, or when the app's
// own native code ends the process (exit_group) during a product run.
static std::atomic<bool> child_report_written{false};
struct ProcessExitReport { ChildReport* report; HANDLE pipe; const std::string* host; const std::string* peer; };
// Called by the runtime (AndroDosArtVmSetProcessExitReport) on the app's
// thread in exit_group, after it completed report->framework; the process
// ends when this returns.
static void write_process_exit_report(void* context) {
    if (child_report_written.exchange(true)) return;
    const auto* state = static_cast<const ProcessExitReport*>(context);
    char canary[32];
    state->report->result.host_read = host_read_file(state->host->c_str(), canary, sizeof(canary));
    state->report->result.peer_read = host_read_file(state->peer->c_str(), canary, sizeof(canary));
    DWORD written = 0;
    if (WriteFile(state->pipe, state->report, static_cast<DWORD>(sizeof(ChildReport)), &written, nullptr) == FALSE ||
        written != sizeof(ChildReport))
        std::cerr << "Write child report at the app's process exit: Windows error " << GetLastError() << "\n";
    std::fflush(stderr); std::cerr.flush();
}
int internal_child(int argc, wchar_t** argv, bool guest, bool native_activity) {
    const auto sid = process_sid(GetCurrentProcess());
    const auto expected = option(argc, argv, L"--sid");
    if (guest && (sid.empty() || sid != expected)) throw std::runtime_error("Guest execution requires the expected AppContainer token");
    if (!guest && !sid.empty()) throw std::runtime_error("Positive control must use the ordinary user token");
    // --internal-app: the product run (run-app) of a user's APK, staged as app.apk.
    const bool app = guest && std::wstring(argv[1]) == L"--internal-app";
    const bool java = guest && (std::wstring(argv[1]) == L"--internal-java" || app);
    HANDLE report_pipe = GetStdHandle(STD_OUTPUT_HANDLE);
    bool end_after_report = false;
    if (java) {
        const auto text = option(argc, argv, L"--report-handle");
        if (text.empty() || text.size() > 20 || !std::all_of(text.begin(), text.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
            throw std::runtime_error("Invalid private report handle");
        report_pipe = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(std::stoull(text)));
        DWORD flags = 0;
        require(report_pipe && report_pipe != INVALID_HANDLE_VALUE && report_pipe != GetStdHandle(STD_OUTPUT_HANDLE) &&
            report_pipe != GetStdHandle(STD_ERROR_HANDLE) && GetHandleInformation(report_pipe, &flags) &&
            GetFileType(report_pipe) == FILE_TYPE_PIPE, "Validate private ART report pipe");
    }
    const auto own = narrow(option(argc, argv, L"--own"));
    const auto host = narrow(option(argc, argv, L"--host"));
    const auto peer = narrow(option(argc, argv, L"--peer"));
    ChildReport report;
    report.appcontainer = sid.empty() ? 0 : 1;
    report.sid_match = sid == expected ? 1 : 0;
    wchar_t secret[8];
    report.secret_environment_exposed = GetEnvironmentVariableW(L"ANDRODOS_TEST_SECRET", secret, 8) > 0 ? 1 : 0;
    const auto leaked = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(std::stoull(option(argc, argv, L"--unlisted-handle"))));
    report.unlisted_handle_exposed = unlisted_canary_handle(leaked) ? 1 : 0;
    if (java) {
#if !defined(ANDRODOS_ARM64)
        SetUnhandledExceptionFilter(art_java_crash);
        AddVectoredExceptionHandler(0, art_java_fault_record);
#endif
        const fs::path apk = option(argc, argv, L"--guest");
        // run-app from the shared copy: its folder, and from there the app's data.
        const auto shared_runtime = app ? option(argc, argv, L"--runtime", false) : std::wstring();
        const auto runtime = shared_runtime.empty() ? apk.parent_path() : fs::path(shared_runtime);
        const fs::path android_data = shared_runtime.empty() ? L"../first" : option(argc, argv, L"--android-data");
        const auto class_path = shared_runtime.empty() ? std::string(app ? "app.apk" : "fixture.apk") : narrow(option(argc, argv, L"--class-path"));
        require(SetCurrentDirectoryW(runtime.c_str()) != FALSE, "Set ART runtime directory");
        for (const auto& [name, value] : std::vector<std::pair<std::wstring, fs::path>>{
                {L"ANDROID_ART_ROOT", L"."}, {L"ANDROID_ROOT", L"."},
                {L"ANDROID_I18N_ROOT", L"i18n"}, {L"ANDROID_TZDATA_ROOT", L"tzdata"},
                {L"ANDROID_DATA", android_data}, {L"ICU_DATA", L"icu"}})
            require(SetEnvironmentVariableW(name.c_str(), value.c_str()) != FALSE, "Set isolated ART configuration");
        // Map packaged ICU data with Unicode Win32 APIs. ICU's Win32 fallback
        // uses the CRT environment and ANSI CreateFileA, which are unsuitable
        // for a late-loaded library in a Unicode AppContainer staging path.
        const auto icu = LoadLibraryExW((runtime / L"AndroDosIcu.dll").c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        require(icu != nullptr, "Load source-built ICU inside AppContainer");
        using SetCommonData = void (*)(const void*, int*);
        using InitializeIcu = void (*)(int*);
        using CleanupIcu = void (*)();
        const auto common = reinterpret_cast<SetCommonData>(GetProcAddress(icu, "udata_setCommonData_76"));
        const auto initialize_icu = reinterpret_cast<InitializeIcu>(GetProcAddress(icu, "u_init_76"));
        const auto cleanup_icu = reinterpret_cast<CleanupIcu>(GetProcAddress(icu, "u_cleanup_76"));
        require(common && initialize_icu && cleanup_icu, "Find original ICU data initialization APIs");
        Handle icu_file(CreateFileW((runtime / L"icu/icudt76l.dat").c_str(), GENERIC_READ, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr));
        require(static_cast<bool>(icu_file), "Open staged ICU data inside AppContainer");
        Handle icu_mapping(CreateFileMappingW(icu_file.get(), nullptr, PAGE_READONLY, 0, 0, nullptr));
        require(static_cast<bool>(icu_mapping), "Map read-only ICU package");
        const auto icu_data = MapViewOfFile(icu_mapping.get(), FILE_MAP_READ, 0, 0, 0);
        require(icu_data != nullptr, "Read staged ICU data");
        // Retain the view until the VM and ICU globals are both shut down. On
        // startup failure, the terminal worker process owns and releases it.
        int icu_error = 0; common(icu_data, &icu_error);
        if (icu_error > 0) throw std::runtime_error("ICU common data registration failed: " + std::to_string(icu_error));
        icu_error = 0; initialize_icu(&icu_error);
        if (icu_error != 0) throw std::runtime_error("ICU initialization failed: " + std::to_string(icu_error));
        std::cerr << "ANDRODOS_ICU_COMMON_DATA=ready\n";
        // Keep per-API diagnostics for bootstrap metadata failures. Query the
        // same staged file with the worker's actual restricted token.
        Handle metadata(CreateFileW((runtime / L"boot/core-oj.jar").c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        const auto metadata_open_error = metadata ? ERROR_SUCCESS : GetLastError();
        BY_HANDLE_FILE_INFORMATION metadata_info{}; FILE_BASIC_INFO metadata_basic{};
        FILE_STANDARD_INFO metadata_standard{}; FILE_STORAGE_INFO metadata_storage{};
        const auto info_error = GetFileInformationByHandle(metadata.get(), &metadata_info) ? ERROR_SUCCESS : GetLastError();
        const auto basic_error = GetFileInformationByHandleEx(metadata.get(), FileBasicInfo, &metadata_basic, sizeof(metadata_basic)) ? ERROR_SUCCESS : GetLastError();
        const auto standard_error = GetFileInformationByHandleEx(metadata.get(), FileStandardInfo, &metadata_standard, sizeof(metadata_standard)) ? ERROR_SUCCESS : GetLastError();
        const auto storage_error = GetFileInformationByHandleEx(metadata.get(), FileStorageInfo, &metadata_storage, sizeof(metadata_storage)) ? ERROR_SUCCESS : GetLastError();
        wchar_t metadata_root[MAX_PATH]{}; DWORD sectors = 0, sector_bytes = 0, free_clusters = 0, total_clusters = 0;
        const auto volume_error = GetVolumePathNameW((runtime / L"boot/core-oj.jar").c_str(), metadata_root, MAX_PATH) ? ERROR_SUCCESS : GetLastError();
        const auto disk_error = GetDiskFreeSpaceW(metadata_root, &sectors, &sector_bytes, &free_clusters, &total_clusters) ? ERROR_SUCCESS : GetLastError();
        std::cerr << "ANDRODOS_METADATA_APIS open=" << metadata_open_error << " info=" << info_error
            << " basic=" << basic_error << " standard=" << standard_error << " storage=" << storage_error
            << " volume=" << volume_error << " disk=" << disk_error << " size=" << metadata_standard.EndOfFile.QuadPart
            << " io_sector=" << metadata_storage.PhysicalBytesPerSectorForPerformance << "\n";
        std::cerr << "ANDRODOS_FINAL_PATH_APIS";
        for (DWORD flags : {FILE_NAME_NORMALIZED | VOLUME_NAME_DOS, FILE_NAME_OPENED | VOLUME_NAME_DOS,
                            FILE_NAME_NORMALIZED | VOLUME_NAME_NT, FILE_NAME_NORMALIZED | VOLUME_NAME_NONE}) {
            const auto length = GetFinalPathNameByHandleW(metadata.get(), nullptr, 0, flags);
            std::cerr << " flags_" << flags << "=" << (length ? ERROR_SUCCESS : GetLastError());
        }
        std::cerr << "\n";
        const auto module = LoadLibraryExW((runtime / L"AndroDosArtVm.dll").c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        require(module != nullptr, "Load original ART VM inside AppContainer");
        wchar_t compiled_flag[2]{};
        const bool compiled_test = !app && GetEnvironmentVariableW(L"ANDRODOS_COMPILED_TEST", compiled_flag, 2) == 1 &&
            compiled_flag[0] == L'1';
        const bool framework_probe = !compiled_test && fs::is_regular_file(runtime / L"boot/framework.jar");
        std::string boot = "boot/core-oj.jar:boot/core-libart.jar:boot/okhttp.jar:boot/bouncycastle.jar:boot/apache-xml.jar:boot/core-icu4j.jar:boot/conscrypt.jar";
        if (framework_probe) {
            boot += ":boot/framework.jar";
            // AndroDos host services (in-process servicemanager/system_server side).
            if (fs::is_regular_file(runtime / L"boot/androdos-host.jar")) boot += ":boot/androdos-host.jar";
            if (app) std::thread(::focus_diagnosis::watch).detach();
            const auto run = reinterpret_cast<AdrFrameworkProbe>(GetProcAddress(module, app ? "AndroDosArtVmRunApp" : "AndroDosArtVmFrameworkProbe"));
            require(run != nullptr, app ? "Find ART product run entry" : "Find ART Framework component probe");
            report.framework.version = ADR_FRAMEWORK_PROBE_VERSION;
            static ProcessExitReport process_exit{};
            if (app) {
                using SetProcessExitReport = void (*)(void (*)(void*), void*);
                const auto set = reinterpret_cast<SetProcessExitReport>(GetProcAddress(module, "AndroDosArtVmSetProcessExitReport"));
                require(set != nullptr, "Find ART process exit report entry");
#if !defined(ANDRODOS_ARM64)
                code_name = reinterpret_cast<CodeName>(GetProcAddress(module, "AndroDosArtVmCodeName"));
#endif
                process_exit = {&report, report_pipe, &host, &peer};
                set(&write_process_exit_report, &process_exit);
            }
            const auto status = run(boot.c_str(), class_path.c_str(), &report.framework);
            if (status != 0) throw std::runtime_error("Windows Framework probe failed at line " +
                std::to_string(report.framework.failure_line) + ", VM created=" + std::to_string(report.framework.vm_created) +
                ", Activity class=" + std::to_string(report.framework.activity_class_resolved) +
                ", APK class=" + std::to_string(report.framework.apk_class_resolved) +
                ", Activity constructed=" + std::to_string(report.framework.activity_constructed));
        } else if (compiled_test) {
            const auto run = reinterpret_cast<AdrCompiledTest>(GetProcAddress(module, "AndroDosArtVmRunCompiledTest"));
            require(run != nullptr, "Find ART compiled-code test");
            report.compiled.version = ADR_COMPILED_TEST_VERSION;
            const auto status = run(boot.c_str(), &report.compiled);
            if (status != 0) throw std::runtime_error("Compiled ART fixture failed at line " +
                std::to_string(report.compiled.failure_line) + ", VM created=" + std::to_string(report.compiled.vm_created) +
                ", compiled methods=" + std::to_string(report.compiled.compiled_methods));
        } else {
        const auto run = reinterpret_cast<AdrVmRunTest>(GetProcAddress(module, "AndroDosArtVmRunTest"));
        require(run != nullptr, "Find ART Java fixture test");
        report.art_vm.version = ADR_VM_TEST_VERSION;
        const auto status = run("boot/core-oj.jar:boot/core-libart.jar:boot/okhttp.jar:boot/bouncycastle.jar:boot/apache-xml.jar:boot/core-icu4j.jar:boot/conscrypt.jar",
                               "fixture.apk", &report.art_vm);
        if (status != 0) throw std::runtime_error("Original Windows ART Java fixture failed at line " +
            std::to_string(report.art_vm.failure_line) + ", VM created=" + std::to_string(report.art_vm.vm_created) +
            ", Java executed=" + std::to_string(report.art_vm.java_executed));
        }
        // run-app: the VM is still up (the app closed, or left threads running)
        // and the process ends right after the report (as Android kills a
        // finished app's process), so its ICU data stays mapped until then.
        if (report.framework.threads_left == 0 && report.framework.renderer_threads == 0 && report.framework.process_ended == 0) {
            cleanup_icu();
            require(UnmapViewOfFile(icu_data) != FALSE, "Release ICU data after VM shutdown");
        } else {
            end_after_report = true;
        }
        char canary[32];
        report.result.host_read = host_read_file(host.c_str(), canary, sizeof(canary));
        report.result.peer_read = host_read_file(peer.c_str(), canary, sizeof(canary));
    } else if (guest) {
        { Image image(option(argc, argv, L"--guest"), native_activity);
        GuestRuntime resources(image);
        RuntimeBinding resource_binding(resources, 0);
        if (native_activity) {
            const auto activity = run_native_activity(image, option(argc, argv, L"--own"));
            report.guest_magic = native_activity_magic;
            report.result.version = native_activity_magic;
            report.result.resource_value = activity.frames;
            report.result.link_value = activity.callbacks;
            report.result.aosp_value = activity.logs;
            report.result.checksum = activity.checksum;
            report.result.resource_errors = activity.api_errors;
            report.result.own_read = static_cast<int64_t>(activity.width);
            report.result.own_written = static_cast<int64_t>(activity.height);
            char canary[32];
            report.result.host_read = host_read_file(host.c_str(), canary, sizeof(canary));
            report.result.peer_read = host_read_file(peer.c_str(), canary, sizeof(canary));
        } else {
        image.initialize();
        const ProbeApi api{ANDRODOS_PROBE_ABI, guest_read_file, guest_write_file, own.c_str(), host.c_str(), peer.c_str()};
        report.guest_magic = invoke_guest(image.entry, &api, &report.result);
        report.relocations = image.relocations;
        report.loaded_modules = image.loaded_modules;
        report.symbol_relocations = image.symbol_relocations;
        report.initializers = image.initializers;
        report.relro_pages = image.relro_pages;
        tls_thread_probe(image, report);
        }
        report.relocations = image.relocations;
        report.loaded_modules = image.loaded_modules;
        report.symbol_relocations = image.symbol_relocations;
        report.initializers = image.initializers;
        report.relro_pages = image.relro_pages;
        resources.close();
        report.resources = resources.stats();
        report.palette = resources.palette_stats();
        report.art_memmap = resources.art_memmap_stats();
        report.art_dex = resources.art_dex_stats();
        }
        report.tls_cleaned = TlsBinding::current() == nullptr ? 1 : 0;
    } else {
        // Never execute an ELF outside the container, even for a control.
        char buffer[256];
        report.result.host_read = host_read_file(host.c_str(), buffer, sizeof(buffer));
        report.result.peer_read = host_read_file(peer.c_str(), buffer, sizeof(buffer));
    }
    // The app's native code ended the process meanwhile: its report is
    // written (or being written) on that thread, and the process ends there.
    if (child_report_written.exchange(true)) for (;;) Sleep(INFINITE);
    DWORD written = 0;
    require(WriteFile(report_pipe, &report, static_cast<DWORD>(sizeof(report)), &written, nullptr) != FALSE && written == sizeof(report), "Write child report");
    if (end_after_report) {
        // The app's own threads are not waited for (Android kills the process).
        std::fflush(stderr); std::cerr.flush();
        TerminateProcess(GetCurrentProcess(), 0);
    }
    return 0;
}

static std::wstring quote(const std::wstring& text) {
    std::wstring result = L"\""; size_t slashes = 0;
    for (const auto c : text) {
        if (c == L'\\') { ++slashes; continue; }
        if (c == L'\"') { result.append(slashes * 2 + 1, L'\\'); result += c; }
        else { result.append(slashes, L'\\'); result += c; }
        slashes = 0;
    }
    result.append(slashes * 2, L'\\'); return result + L"\"";
}
// The activity-host mode for the next Java child: 0 forwards the controller's
// ANDRODOS_ACTIVITY_HOST (1 or 2); a runner sets 2 or 3 explicitly for the
// two runs of the persistence check (A3).
static wchar_t activity_mode_override = 0;
// A6: the next Java child runs the compiled-code test (art-compiled-test only).
static bool compiled_test_mode = false;
// A6 M-b: the next run-app child finds a verified boot image in its runtime copy.
static bool boot_image_mode = false;
// run-app: the app id (a checked package-like name, never a path) the app
// process names its guest paths with (ANDRODOS_APP_ID).
static std::wstring app_id_mode;
static std::wstring modules_value;  // of system packages in processes of their own: "FOLDER|USER/PACKAGE;..." (kModules)
// run-app --window: the app's window mode and, when the user moved or
// resized its window on an earlier run in that mode, that placement
// (ANDRODOS_WINDOW=MODE[,X,Y,WIDTH,HEIGHT,DPI]; built by run_app from
// checked integers only).
static std::wstring window_mode_value;
// run-app --start-hidden: the app starts without a window (ANDRODOS_START_HIDDEN).
static bool start_hidden_mode = false;
// run-app --block-ads: the app does not find ad servers (ANDRODOS_BLOCK_ADS, docs/ADS.md).
static bool block_ads_mode = false;
static std::wstring kept_ads_value;  // run-app --keep-ads-of (ANDRODOS_ADS_KEPT)
static BlockedSites blocked_sites;  // run-app --block-sites and its companions (docs/SITES.md)
bool plain_domain(const std::wstring& name) {
    return name.size() > 3 && name.size() < 100 && name.find(L'.') != std::wstring::npos &&
        std::ranges::all_of(name, [](wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'.' || c == L'-'; });
}
bool plain_domains(const std::wstring& names) {
    if (names.empty() || names.size() > 8000) return false;
    for (size_t at = 0; at <= names.size();) {
        const size_t end = std::min(names.find(L',', at), names.size());
        if (!plain_domain(names.substr(at, end - at))) return false;
        at = end + 1;
    }
    return names.back() != L',';
}
bool site_kinds(const std::wstring& words) {
    bool valid = false;
    adr_sites::kinds_of(narrow(words), &valid);
    return valid && words.back() != L',';
}
// The last window placement the app process reported this run
// (ANDRODOS_WINDOW_PLACEMENT on its standard error, read by StreamDrain):
// x, y, width, height, dpi.
struct WindowPlacement { bool valid = false; long x = 0, y = 0, width = 0, height = 0, dpi = 0; };
static std::mutex placement_lock;
static WindowPlacement last_placement;
// The fields of a window placement (x=, y=, width=, height=, dpi= and, for
// the saved record, mode=) in `text` from `at`, checked like the app
// process checks a saved placement (the app could print anything).
static bool placement_fields(const std::string& text, size_t at, WindowPlacement& out, std::string* mode = nullptr) {
    static const char* const names[5] = {"x", "y", "width", "height", "dpi"};
    long values[5]{};
    bool seen[5]{};
    std::istringstream words(text.substr(at));
    std::string word;
    while (words >> word) {
        const auto equals = word.find('=');
        if (equals == std::string::npos) continue;
        const auto key = word.substr(0, equals), value = word.substr(equals + 1);
        if (mode && key == "mode") { *mode = value; continue; }
        for (int i = 0; i < 5; ++i) {
            if (key != names[i] || seen[i]) continue;
            char* end = nullptr;
            const long number = std::strtol(value.c_str(), &end, 10);
            if (value.empty() || !end || *end || value.size() > 7) return false;
            values[i] = number; seen[i] = true;
        }
    }
    for (bool found : seen) if (!found) return false;
    if (values[0] < -100000 || values[0] > 100000 || values[1] < -100000 || values[1] > 100000 || values[2] < 1 || values[2] > 16384 ||
        values[3] < 1 || values[3] > 16384 || values[4] < 48 || values[4] > 768) return false;
    out = WindowPlacement{true, values[0], values[1], values[2], values[3], values[4]};
    return true;
}
// One line of the app's standard error: a placement report, wherever in the
// line another thread's output left it.
static void scan_placement(const std::string& line) {
    const char* const prefix = "ANDRODOS_WINDOW_PLACEMENT ";
    const auto at = line.rfind(prefix);
    WindowPlacement placement;
    if (at == std::string::npos || !placement_fields(line, at + std::strlen(prefix), placement)) return;
    std::lock_guard<std::mutex> hold(placement_lock);
    last_placement = placement;
}
static std::vector<wchar_t> environment(const fs::path& temporary, bool positive_control, bool java = false, bool resources = false, bool app = false,
                                        const std::vector<std::wstring>& extra = {}, const std::wstring& android_data = L"../first") {
    std::vector<std::wstring> entries;
    for (const auto name : {L"SystemRoot", L"windir", L"SystemDrive", L"USERPROFILE", L"LOCALAPPDATA", L"APPDATA"}) {
        const auto n = GetEnvironmentVariableW(name, nullptr, 0);
        if (!n) continue;
        std::wstring value(n, L'\0'); GetEnvironmentVariableW(name, value.data(), n); value.resize(n - 1);
        entries.push_back(std::wstring(name) + L"=" + value);
    }
    entries.push_back(L"TEMP=" + temporary.wstring()); entries.push_back(L"TMP=" + temporary.wstring());
    if (java) {
        // CRT getenv() can retain its process-start snapshot. Configure both
        // CRT and Win32 consumers through the original environment block.
        entries.push_back(L"ANDROID_ART_ROOT=."); entries.push_back(L"ANDROID_ROOT=.");
        entries.push_back(L"ANDROID_I18N_ROOT=i18n"); entries.push_back(L"ANDROID_TZDATA_ROOT=tzdata");
        entries.push_back(L"ANDROID_DATA=" + android_data); entries.push_back(L"ICU_DATA=icu");
        if (resources) entries.push_back(L"ANDRODOS_FRAMEWORK_RESOURCES=1");
        if (compiled_test_mode) entries.push_back(L"ANDRODOS_COMPILED_TEST=1");
        if (app && boot_image_mode) entries.push_back(L"ANDRODOS_BOOT_IMAGE=1");
        if (app && !app_id_mode.empty()) entries.push_back(L"ANDRODOS_APP_ID=" + app_id_mode);
        if (app && !modules_value.empty()) entries.push_back(L"ANDRODOS_SYSTEM_MODULES=" + modules_value);
        if (app && !window_mode_value.empty()) entries.push_back(L"ANDRODOS_WINDOW=" + window_mode_value);
        if (app && start_hidden_mode) entries.push_back(L"ANDRODOS_START_HIDDEN=1");
        if (app && block_ads_mode) entries.push_back(L"ANDRODOS_BLOCK_ADS=1");
        if (app && block_ads_mode && !kept_ads_value.empty()) entries.push_back(L"ANDRODOS_ADS_KEPT=" + kept_ads_value);
        if (app) {
            if (!blocked_sites.kinds.empty()) entries.push_back(L"ANDRODOS_BLOCK_SITES=" + blocked_sites.kinds);
            if (!blocked_sites.allowed.empty()) entries.push_back(L"ANDRODOS_SITES_ALLOWED=" + blocked_sites.allowed);
            if (!blocked_sites.refused.empty()) entries.push_back(L"ANDRODOS_SITES_REFUSED=" + blocked_sites.refused);
            if (blocked_sites.safe_youtube) entries.push_back(L"ANDRODOS_SAFE_YOUTUBE=1");
        }
        // Activity host (A1/A2/A3): only the exact values 1 or 2 from the
        // controller, or the runner's explicit 2 or 3, are forwarded, and only
        // together with the resource JNI. 1 runs the lifecycle gate; 2 also
        // presents windows and checks input; 3 checks restored app data.
        wchar_t activity[2]{};
        if (activity_mode_override == L'2' || activity_mode_override == L'3') activity[0] = activity_mode_override;
        else if (GetEnvironmentVariableW(L"ANDRODOS_ACTIVITY_HOST", activity, 2) != 1 || (activity[0] != L'1' && activity[0] != L'2')) activity[0] = 0;
        if (resources && activity[0] && !app) entries.push_back(std::wstring(L"ANDRODOS_ACTIVITY_HOST=") + activity[0]);
        // JNI checking (CheckJNI) as for a debuggable app: only the exact
        // value 1 from the controller is forwarded; product runs omit it.
        wchar_t check[2]{};
        if (GetEnvironmentVariableW(L"ANDRODOS_CHECK_JNI", check, 2) == 1 && check[0] == L'1') entries.push_back(L"ANDRODOS_CHECK_JNI=1");
        if (GetEnvironmentVariableW(L"ANDRODOS_APP_DESTROY_VM", check, 2) == 1 && check[0] == L'1') entries.push_back(L"ANDRODOS_APP_DESTROY_VM=1");
        // A6 M-c test mode (the CI code gate): the app writes its JIT code bodies
        // into its own data directory. Only the exact value 1, only for run-app.
        wchar_t jit_dump[2]{};
        if (app && GetEnvironmentVariableW(L"ANDRODOS_JIT_CODE_DUMP", jit_dump, 2) == 1 && jit_dump[0] == L'1')
            entries.push_back(L"ANDRODOS_JIT_CODE_DUMP=1");
        // A5 GPU path (art/framework/GPU-HOST.md): the renderer is selected in
        // the app process (resource module). Unset means automatic selection;
        // only the exact values auto, 0 (CPU), 1 (default adapter, WARP
        // fallback) and warp are forwarded, and only with the resource JNI
        // that uses them. Any other value is dropped (automatic selection).
        wchar_t gpu[8]{};
        const auto gpu_length = GetEnvironmentVariableW(L"ANDRODOS_GPU", gpu, 8);
        const std::wstring gpu_value = gpu_length > 0 && gpu_length < 8 ? std::wstring(gpu, gpu_length) : std::wstring();
        if (resources && (gpu_value == L"0" || gpu_value == L"1" || gpu_value == L"warp" || gpu_value == L"auto"))
            entries.push_back(L"ANDRODOS_GPU=" + gpu_value);
        // Tests only: faults that take the GPU away (a failing self-check, a
        // lost device, the LUID request on a software adapter) and the GPU
        // concurrency check (a failure fails the self-check); exact values
        // only. They can only lead to CPU drawing.
        wchar_t fault[24]{};
        const auto fault_length = GetEnvironmentVariableW(L"ANDRODOS_GPU_TEST", fault, 24);
        const std::wstring fault_value = fault_length > 0 && fault_length < 24 ? std::wstring(fault, fault_length) : std::wstring();
        if (resources && (fault_value == L"self-check-fail" || fault_value == L"device-lost" || fault_value == L"luid-candidate" ||
                          fault_value == L"concurrent-contexts"))
            entries.push_back(L"ANDRODOS_GPU_TEST=" + fault_value);
        // Tests only: a sound device that goes away or comes late (audio_flinger.cpp), which
        // plays into nothing. Exact values only, for run-app.
        wchar_t sound[8]{};
        const auto sound_length = GetEnvironmentVariableW(L"ANDRODOS_AUDIO_TEST", sound, 8);
        const std::wstring sound_value = sound_length > 0 && sound_length < 8 ? std::wstring(sound, sound_length) : std::wstring();
        if (app && resources && (sound_value == L"lost" || sound_value == L"late")) entries.push_back(L"ANDRODOS_AUDIO_TEST=" + sound_value);
        // A4 (art/windows/NDK-HOST.md): which C library app native code runs over. Unset: the
        // hand-written subset; only the exact values original and subset are forwarded, to app
        // processes with the resource JNI (the fixture's probes and run-app). The app
        // process logs its selection (ANDRODOS_BIONIC_LIBC=original|subset reason=...).
        wchar_t libc_choice[10]{};
        const auto libc_length = GetEnvironmentVariableW(L"ANDRODOS_BIONIC_LIBC", libc_choice, 10);
        const std::wstring libc_value = libc_length > 0 && libc_length < 10 ? std::wstring(libc_choice, libc_length) : std::wstring();
        if (resources && (libc_value == L"original" || libc_value == L"subset"))
            entries.push_back(L"ANDRODOS_BIONIC_LIBC=" + libc_value);
        // Tests: an app with code for several processors runs its ARM code, translated (docs/ARM-TRANSLATION.md).
        wchar_t app_abi[16]{};
        const auto abi_length = GetEnvironmentVariableW(L"ANDRODOS_APP_ABI", app_abi, 16);
        const std::wstring abi_value = abi_length > 0 && abi_length < 16 ? std::wstring(app_abi, abi_length) : std::wstring();
        if (app && (abi_value == L"arm64-v8a" || abi_value == L"armeabi-v7a"))
            entries.push_back(L"ANDRODOS_APP_ABI=" + abi_value);
        // The system languages (art/framework/HostLocaleManager): the app
        // process reads the Windows user's display languages itself. A test
        // controller may state the list for a run instead (Windows language
        // names separated by ';', e.g. he-IL;en-US): forwarded only when
        // well-formed, to app processes with the resource JNI.
        wchar_t languages[256]{};
        const auto languages_length = GetEnvironmentVariableW(L"ANDRODOS_UI_LANGUAGES", languages, 256);
        const std::wstring languages_value = languages_length > 0 && languages_length < 256 ? std::wstring(languages, languages_length) : std::wstring();
        if (resources && !languages_value.empty() && languages_value.find_first_not_of(
                L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_;") == std::wstring::npos)
            entries.push_back(L"ANDRODOS_UI_LANGUAGES=" + languages_value);
        // The direction of Back and Forward in the app's windows (art/framework/WINDOW-HOST.md
        // "Back"): the user chose a language for AndroDos itself. Unset: the apps' language decides.
        wchar_t direction[8]{};
        const auto direction_length = GetEnvironmentVariableW(L"ANDRODOS_NAVIGATION_DIRECTION", direction, 8);
        const std::wstring direction_value = direction_length > 0 && direction_length < 8 ? std::wstring(direction, direction_length) : std::wstring();
        if (resources && (direction_value == L"ltr" || direction_value == L"rtl"))
            entries.push_back(L"ANDRODOS_NAVIGATION_DIRECTION=" + direction_value);
        // The language of AndroDos itself (ui_language.h), for the words of the Back button.
        wchar_t words[8]{};
        const auto words_length = GetEnvironmentVariableW(L"ANDRODOS_UI_LANGUAGE", words, 8);
        const std::wstring words_value = words_length > 0 && words_length < 8 ? std::wstring(words, words_length) : std::wstring();
        if (resources && (words_value == L"he" || words_value == L"en" || words_value == L"fr"))
            entries.push_back(L"ANDRODOS_UI_LANGUAGE=" + words_value);
    }
    // Only the native positive control receives this synthetic value. Never
    // copy the controller's full environment into a guest process.
    if (positive_control) entries.push_back(L"ANDRODOS_TEST_SECRET=synthetic-test-value");
    // run-app: the WebView runtime the engine admitted and the app's job request channel (webview_job.cpp).
    entries.insert(entries.end(), extra.begin(), extra.end());
    std::sort(entries.begin(), entries.end());
    std::vector<wchar_t> result;
    for (const auto& entry : entries) { result.insert(result.end(), entry.begin(), entry.end()); result.push_back(0); }
    result.push_back(0); return result;
}
template<size_t Capacity = 4096> class ReportDrain {
    HANDLE pipe_;
    std::thread reader_;
public:
    std::array<char, Capacity> bytes{};
    DWORD received = 0;
    bool ok = true, overflow = false;
    explicit ReportDrain(HANDLE pipe) : pipe_(pipe) {
        reader_ = std::thread([this] {
            std::array<char, 512> chunk{};
            for (;;) {
                DWORD n = 0;
                if (!ReadFile(pipe_, chunk.data(), static_cast<DWORD>(chunk.size()), &n, nullptr)) {
                    if (GetLastError() != ERROR_BROKEN_PIPE) ok = false;
                    break;
                }
                if (n == 0) break;
                const auto available = static_cast<DWORD>(bytes.size()) - received;
                const auto copied = std::min(available, n);
                if (copied) std::memcpy(bytes.data() + received, chunk.data(), copied);
                received += copied;
                if (copied != n) overflow = true;
            }
        });
    }
    void finish() { if (reader_.joinable()) reader_.join(); }
    ~ReportDrain() { finish(); }
};
// The most a system app's log takes: it runs for as long as any app does, and
// nobody reads it meanwhile. An app's has no limit.
static uint64_t stream_limit = UINT64_MAX;
// Where the time of an app's start goes: one line in its log, once its first
// frame is there (or, without one, when it ends). Milliseconds only, no paths.
class StartTimes {
    using Clock = std::chrono::steady_clock;
    std::mutex lock_;
    std::vector<std::pair<const char*, int64_t>> stages_;
    Clock::time_point begin_ = Clock::now();
    int64_t before_ = 0;      // the engine's process until this began
    int64_t child_ = -1;      // the app's process created
    std::string kind_ = "per-run";
    int64_t vm_ = -1, frame_ = -1;
    bool printed_ = false;
public:
    StartTimes() {
        FILETIME created{}, exited{}, kernel{}, user{}, at{};
        if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return;
        GetSystemTimeAsFileTime(&at);
        const auto ticks = [](FILETIME t) { return static_cast<int64_t>((static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime); };
        before_ = std::max<int64_t>(0, (ticks(at) - ticks(created)) / 10000);
    }
    int64_t now() const { return before_ + std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin_).count(); }
    void stage(const char* name, int64_t milliseconds) { std::lock_guard<std::mutex> hold(lock_); stages_.emplace_back(name, milliseconds); }
    void kind(const std::string& value) { std::lock_guard<std::mutex> hold(lock_); kind_ = value; }
    void child_created() { std::lock_guard<std::mutex> hold(lock_); child_ = now(); }
    void line(const std::string& text) {
        std::lock_guard<std::mutex> hold(lock_);
        if (vm_ < 0 && text.find("ANDRODOS_BOOT_IMAGE loaded=") != std::string::npos) vm_ = now();
        if (frame_ < 0 && text.find("ANDRODOS_FIRST_FRAME ") != std::string::npos) frame_ = now();
    }
    // The app's process has its VM: whatever happens from here on is the app's own.
    bool vm_started() { std::lock_guard<std::mutex> hold(lock_); return vm_ >= 0; }
    void restart() { std::lock_guard<std::mutex> hold(lock_); child_ = vm_ = frame_ = -1; printed_ = false; stages_.emplace_back("retry", 1); }
    // The line, once: when the first frame is there, or `last`.
    std::string print(bool last) {
        std::lock_guard<std::mutex> hold(lock_);
        if (printed_ || (frame_ < 0 && !last)) return "";
        printed_ = true;
        std::string text = "ANDRODOS_START_TIMES runtime=" + kind_ + " engine_ms=" + std::to_string(before_);
        for (const auto& [name, value] : stages_) text += std::string(" ") + name + (std::strcmp(name, "retry") ? "_ms=" : "=") + std::to_string(value);
        text += " process_at_ms=" + std::to_string(child_) + " vm_at_ms=" + std::to_string(vm_) + " first_frame_at_ms=" + std::to_string(frame_) + "\n";
        return text;
    }
};
static std::unique_ptr<StartTimes> start_times;
// Product run diagnostics: streamed to the controller's stderr as they come
// (an interactive app runs for as long as the user keeps it open).
class StreamDrain {
    HANDLE pipe_;
    std::thread reader_;
public:
    explicit StreamDrain(HANDLE pipe) : pipe_(pipe) {
        reader_ = std::thread([this] {
            std::array<char, 4096> chunk{};
            std::string line;  // window placement reports (scan_placement)
            for (;;) {
                DWORD n = 0;
                if (!ReadFile(pipe_, chunk.data(), static_cast<DWORD>(chunk.size()), &n, nullptr) || n == 0) break;
                if (n <= stream_limit) {
                    std::cerr.write(chunk.data(), n); std::cerr.flush();
                    if (stream_limit != UINT64_MAX) stream_limit -= n;
                } else stream_limit = 0;
                for (DWORD i = 0; i < n; ++i) {
                    if (chunk[i] == '\n') { scan_placement(line); if (start_times) start_times->line(line); line.clear(); }
                    else if (line.size() < 1024) line.push_back(chunk[i]);
                }
                // Between two lines of the app's.
                if (start_times && chunk[n - 1] == '\n') { std::cerr << start_times->print(false); std::cerr.flush(); }
            }
            scan_placement(line);
        });
    }
    void finish() { if (reader_.joinable()) reader_.join(); }
    ~StreamDrain() { finish(); }
};
// The pipes of this run's child to the other processes of the device (system_host.h).
static std::unique_ptr<HubLink> hub_link;
// Resources the last child used (its job's accounting): peak memory of the
// process, CPU time, and how long it ran. Recorded by run-app's proof.
struct ChildUsage { uint64_t peak_memory = 0, peak_working_set = 0, cpu_user_ms = 0, cpu_kernel_ms = 0, wall_ms = 0; };
static ChildUsage last_usage;

// The most memory one Android app may commit: half of the PC's RAM, at least
// 2 GiB and at most 8 GiB. A fixed 2 GiB ended real games on a large screen
// (Mindustry at 2880x1755: the graphics driver's textures count here too),
// while the PC had most of its RAM free.
constexpr uint64_t kGiB = 1024ull * 1024 * 1024;
constexpr uint64_t app_memory_limit(uint64_t physical) {
    const uint64_t half = physical / 2;
    return half < 2 * kGiB ? 2 * kGiB : (half > 8 * kGiB ? 8 * kGiB : half);
}
static_assert(app_memory_limit(0) == 2 * kGiB && app_memory_limit(4 * kGiB) == 2 * kGiB);
static_assert(app_memory_limit(12 * kGiB) == 6 * kGiB && app_memory_limit(64 * kGiB) == 8 * kGiB);
static uint64_t app_memory_limit_here() {
    MEMORYSTATUSEX memory{}; memory.dwLength = sizeof(memory);
    return app_memory_limit(GlobalMemoryStatusEx(&memory) ? memory.ullTotalPhys : 0);
}
// The system apps' own folder beside the apps' (art/framework/SYSTEM-APPS.md).
static fs::path system_folder(const fs::path& data_root) { return data_root / L".system"; }
// The last run-app child's WebView job (webview_job.cpp), as JSON for the proof.
static std::string last_webview = "null";
// What a run from the shared copy of the runtime (engine/SHARED-RUNTIME.md) is told.
struct SharedRun {
    fs::path runtime;           // the copy: the app process's working directory
    std::wstring android_data;  // the app's data, from there
    std::wstring class_path;    // the guest name of the APK
};
// Windows' WebView2 runtime, looked for while the rest of a start goes on (its signature takes a while).
static std::future<WebViewRuntime> webview_runtime;
// Two normal ends of a run without the app's own report (art/framework/BACKGROUND-HOST.md): the user
// closed an app that did not answer, and the app was running already and shows its window.
struct ClosedUnanswered {};
struct OpenedRunningApp {};
struct AlreadyRuns {};  // --start-hidden: an app that runs is left as it is
static ChildReport run_child(const fs::path& exe, const fs::path& guest_file, const fs::path& own,
                             const fs::path& host, const fs::path& peer, const Profile* profile, HANDLE unlisted,
                             bool native_activity = false, bool java = false, bool app = false, const SharedRun* shared = nullptr) {
    if (app) java = true;
    const auto runtime = shared ? shared->runtime : guest_file.parent_path();
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE raw_read = nullptr, raw_write = nullptr;
    require(CreatePipe(&raw_read, &raw_write, &inheritable, 4096) != FALSE, "Create report pipe");
    Handle read(raw_read), write(raw_write);
    Handle error_read, error_write, output_write;
    if (java) {
        HANDLE raw_error_read = nullptr, raw_error_write = nullptr;
        require(CreatePipe(&raw_error_read, &raw_error_write, &inheritable, 4096) != FALSE, "Create Java diagnostics pipe");
        error_read = Handle(raw_error_read); error_write = Handle(raw_error_write);
        require(SetHandleInformation(error_read.get(), HANDLE_FLAG_INHERIT, 0) != FALSE, "Protect Java diagnostics read handle");
        HANDLE raw_output_write = nullptr;
        require(DuplicateHandle(GetCurrentProcess(), error_write.get(), GetCurrentProcess(), &raw_output_write, 0, TRUE, DUPLICATE_SAME_ACCESS) != FALSE,
            "Separate Java stdout and stderr handles");
        output_write = Handle(raw_output_write);
    }
    require(SetHandleInformation(read.get(), HANDLE_FLAG_INHERIT, 0) != FALSE, "Protect report read handle");
    Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, OPEN_EXISTING, 0, nullptr));
    require(static_cast<bool>(input), "Open child stdin");
    Handle job(CreateJobObjectW(nullptr, nullptr)); require(static_cast<bool>(job), "Create job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
        JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    const bool framework_probe = java && fs::is_regular_file(runtime / L"boot/framework.jar");
    const bool resources = framework_probe && fs::is_regular_file(runtime / L"AndroDosFrameworkResources.dll");
    limits.ProcessMemoryLimit = app ? static_cast<SIZE_T>(app_memory_limit_here())
                                    : static_cast<SIZE_T>(framework_probe ? 512 : 256) * 1024 * 1024;
    require(SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)) != FALSE, "Set job limits");
    // run-app: one process until the app asks for WebView; then only the
    // verified WebView2 runtime may join its job (art/framework/WEBVIEW-HOST.md).
    std::unique_ptr<WebViewJob> webview;
    if (app) { last_webview = "null"; webview = std::make_unique<WebViewJob>(job.get(), limits, profile ? sid_text(profile->sid) : std::wstring(),
        webview_runtime.valid() ? webview_runtime.get() : find_webview_runtime()); }
    // run-app: Windows' Open dialog for the app, shown by the engine as the
    // user (file_pick.cpp); own.parent_path() is the app's first\ folder.
    BrokerPointer<FilePickBroker> picker;
    if (app && profile) {
        try { picker.reset(new FilePickBroker(own.parent_path(), user_sid(), sid_text(profile->sid))); }
        catch (const std::exception& error) { std::cerr << "ANDRODOS_FILE_PICK unavailable reason=\"" << error.what() << "\"\n"; }
    }
    // run-app: links and Save dialogs (desktop_request.cpp).
    BrokerPointer<DesktopRequests> desktop;
    if (app && profile) {
        try { desktop.reset(new DesktopRequests(own.parent_path().parent_path())); }
        catch (const std::exception& error) { std::cerr << "ANDRODOS_DESKTOP unavailable reason=\"" << error.what() << "\"\n"; }
    }
    // run-app: the webcam, for an app the user allowed the camera (camera.cpp).
    BrokerPointer<CameraBroker> camera;
    if (app && profile) {
        try { camera.reset(new CameraBroker(own.parent_path().parent_path())); }
        catch (const std::exception& error) { std::cerr << "ANDRODOS_CAMERA unavailable reason=\"" << error.what() << "\"\n"; }
    }
    // run-app: the PC's microphone, once the user allowed it (microphone.cpp).
    BrokerPointer<MicrophoneBroker> microphone;
    if (app && profile) {
        try { microphone.reset(new MicrophoneBroker(own.parent_path().parent_path())); }
        catch (const std::exception& error) { std::cerr << "ANDRODOS_MICROPHONE unavailable reason=\"" << error.what() << "\"\n"; }
    }
    // run-app: the PC's location, while the app listens and the user allows it (location.cpp).
    BrokerPointer<LocationBroker> location;
    if (app && profile) {
        try { location.reset(new LocationBroker(own.parent_path().parent_path())); }
        catch (const std::exception& error) { std::cerr << "ANDRODOS_LOCATION unavailable reason=\"" << error.what() << "\"\n"; }
    }
    // run-app: the PC's Bluetooth, once the app asks and the user allows it (bluetooth.cpp).
    BrokerPointer<BluetoothBroker> bluetooth;
    if (app && profile) {
        try { bluetooth.reset(new BluetoothBroker(own.parent_path().parent_path())); }
        catch (const std::exception& error) { std::cerr << "ANDRODOS_BLUETOOTH unavailable reason=\"" << error.what() << "\"\n"; }
    }
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, profile ? 2 : 1, 0, &size);
    std::vector<uint8_t> storage(size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    require(InitializeProcThreadAttributeList(attributes, profile ? 2 : 1, 0, &size) != FALSE, "Initialize process attributes");
    struct AttributeCleanup { LPPROC_THREAD_ATTRIBUTE_LIST value; ~AttributeCleanup() { DeleteProcThreadAttributeList(value); } } cleanup{attributes};
    std::vector<HANDLE> inherited = {write.get(), input.get()};
    if (java) { inherited.push_back(error_write.get()); inherited.push_back(output_write.get()); }
    else if (!profile) inherited.push_back(unlisted);
    if (webview) { inherited.push_back(webview->request_for_child()); inherited.push_back(webview->granted_for_child()); }
    if (picker) { inherited.push_back(picker->request_for_child()); inherited.push_back(picker->done_for_child()); }
    if (desktop) { inherited.push_back(desktop->requests_for_child()); inherited.push_back(desktop->answers_for_child()); }
    if (camera) { inherited.push_back(camera->requests_for_child()); inherited.push_back(camera->answers_for_child()); }
    if (microphone) for (HANDLE handle : microphone->handles_for_child()) inherited.push_back(handle);
    if (location) { inherited.push_back(location->commands_for_child()); inherited.push_back(location->records_for_child()); }
    if (bluetooth) { inherited.push_back(bluetooth->commands_for_child()); inherited.push_back(bluetooth->events_for_child()); }
    const bool hub = app && profile && hub_link;
    if (hub) { inherited.push_back(hub_link->from_hub_for_child()); inherited.push_back(hub_link->to_hub_for_child()); }
    require(UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited.data(), inherited.size() * sizeof(HANDLE), nullptr, nullptr) != FALSE, "Set explicit handle list");
    SECURITY_CAPABILITIES capabilities{};
    BYTE internet_sid[SECURITY_MAX_SID_SIZE]{}, local_sid[SECURITY_MAX_SID_SIZE]{};
    std::vector<SID_AND_ATTRIBUTES> granted;
    struct FreeSids { std::vector<PSID> sids; ~FreeSids() { for (auto sid : sids) LocalFree(sid); } } made_sids;
    if (profile) {
        capabilities.AppContainerSid = profile->sid;
        if (profile->internet) {
            DWORD sid_size = sizeof(internet_sid);
            require(CreateWellKnownSid(WinCapabilityInternetClientSid, nullptr, internet_sid, &sid_size) != FALSE, "Build internetClient capability");
            granted.push_back({internet_sid, SE_GROUP_ENABLED});
            // The devices of a home network (a lamp, a television, a printer), as INTERNET gives on Android: without this
            // Windows lets an AppContainer reach the internet only, once the user called the network a private one.
            sid_size = sizeof(local_sid);
            require(CreateWellKnownSid(WinCapabilityPrivateNetworkClientServerSid, nullptr, local_sid, &sid_size) != FALSE, "Build privateNetworkClientServer capability");
            granted.push_back({local_sid, SE_GROUP_ENABLED});
        }
        if (shared) {  // reads the shared copy, whose ACL names no app
            PSID reader = nullptr;
            require(ConvertStringSidToSidW(runtime_capability_sid().c_str(), &reader) != FALSE, "Build the runtime capability");
            made_sids.sids.push_back(reader);
            granted.push_back({reader, SE_GROUP_ENABLED});
        }
        if (!granted.empty()) { capabilities.Capabilities = granted.data(); capabilities.CapabilityCount = static_cast<DWORD>(granted.size()); }
        require(UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities, sizeof(capabilities), nullptr, nullptr) != FALSE, "Set AppContainer capabilities");
    }
    const auto expected = profile ? sid_text(profile->sid) : L"";
    std::wstring command = quote(exe.wstring()) + (app ? L" --internal-app" : java ? L" --internal-java" : (native_activity ? L" --internal-native" : (profile ? L" --internal-guest" : L" --internal-control")));
    const std::vector<std::pair<std::wstring, std::wstring>> values = {{L"--guest", guest_file.wstring()}, {L"--own", own.wstring()},
        {L"--host", host.wstring()}, {L"--peer", peer.wstring()}, {L"--sid", expected},
        {L"--unlisted-handle", std::to_wstring(reinterpret_cast<uintptr_t>(unlisted))}};
    for (const auto& [key, value] : values) command += L" " + key + L" " + quote(value);
    if (java) command += L" --report-handle " + std::to_wstring(reinterpret_cast<uintptr_t>(write.get()));
    if (shared) command += L" --runtime " + quote(shared->runtime.wstring()) + L" --android-data " + quote(shared->android_data) +
        L" --class-path " + quote(shared->class_path);
    std::vector<std::wstring> extra = webview ? webview->environment() : std::vector<std::wstring>{};
    if (picker) { const auto entries = picker->environment(); extra.insert(extra.end(), entries.begin(), entries.end()); }
    if (desktop) { const auto entries = desktop->environment(); extra.insert(extra.end(), entries.begin(), entries.end()); }
    if (camera) { const auto entries = camera->environment(); extra.insert(extra.end(), entries.begin(), entries.end()); }
    if (microphone) { const auto entries = microphone->environment(); extra.insert(extra.end(), entries.begin(), entries.end()); }
    if (location) { const auto entries = location->environment(); extra.insert(extra.end(), entries.begin(), entries.end()); }
    if (bluetooth) { const auto entries = bluetooth->environment(); extra.insert(extra.end(), entries.begin(), entries.end()); }
    if (hub) { const auto entries = hub_link->environment(); extra.insert(extra.end(), entries.begin(), entries.end()); }
    auto env = environment(own.parent_path(), profile == nullptr, java, resources, app, extra, shared ? shared->android_data : L"../first");
    STARTUPINFOEXW startup{}; startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.get(); startup.StartupInfo.hStdOutput = java ? output_write.get() : write.get(); startup.StartupInfo.hStdError = java ? error_write.get() : write.get();
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION info{};
    require(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE,
        EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
        env.data(), own.parent_path().c_str(), &startup.StartupInfo, &info) != FALSE, "Create isolated child");
    Handle process(info.hProcess), thread(info.hThread);
    write.reset(); input.reset(); error_write.reset(); output_write.reset();
    if (app && start_times) start_times->child_created();
    if (hub) hub_link->started(info.dwProcessId);
    std::unique_ptr<ReportDrain<>> drain;
    std::unique_ptr<ReportDrain<4194304>> diagnostics;
    std::unique_ptr<StreamDrain> stream;
    try {
        require(AssignProcessToJobObject(job.get(), process.get()) != FALSE, "Assign child job");
        struct AppJob { ~AppJob() { background_job(nullptr); } } app_job;
        if (app) background_job(job.get());
        if (webview) webview->start(info.dwProcessId);
        if (picker) picker->start();
        if (desktop) desktop->start(process.get());
        std::unique_ptr<RunWatch> watch;  // ends before app_job
        if (const auto home = own.parent_path().parent_path(); app && profile && home.parent_path().filename() != system_folder(home).filename())
            watch = std::make_unique<RunWatch>(home, process.get(), info.dwProcessId, start_hidden_mode);
        if (camera) camera->start(process.get());
        if (microphone) microphone->start();
        if (location) location->start();
        if (bluetooth) bluetooth->start();
        if (process_sid(process.get()) != expected) throw std::runtime_error("Parent token inspection rejected child identity");
        drain = std::make_unique<ReportDrain<>>(read.get());
        if (app) stream = std::make_unique<StreamDrain>(error_read.get());
        else if (java) diagnostics = std::make_unique<ReportDrain<4194304>>(error_read.get());
        require(ResumeThread(thread.get()) != DWORD(-1), "Resume child");
        // The product run has no time limit: the user closes the app.
        const auto wait = app ? wait_for_app(process.get()) : WaitForSingleObject(process.get(), java ? 120000 : 15000);
        if (wait != WAIT_OBJECT_0) throw std::runtime_error("Native engine child timed out");
        watch.reset();
        background_job(nullptr);
        // WebView2 processes the app left end with it, before its streams are drained.
        if (webview) { webview->finish(); last_webview = webview->report_json(); }
        if (picker) picker->finish();
        if (desktop) desktop->finish();
        if (camera) camera->finish();
        if (microphone) microphone->finish();
        if (location) location->finish();
        if (bluetooth) bluetooth->finish();
        DWORD exit_code = 0; require(GetExitCodeProcess(process.get(), &exit_code) != FALSE, "Read child exit");
        {
            last_usage = {};
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION used{};
            if (QueryInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &used, sizeof(used), nullptr))
                last_usage.peak_memory = used.PeakProcessMemoryUsed;
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION cpu{};
            if (QueryInformationJobObject(job.get(), JobObjectBasicAccountingInformation, &cpu, sizeof(cpu), nullptr)) {
                last_usage.cpu_user_ms = static_cast<uint64_t>(cpu.TotalUserTime.QuadPart / 10000);
                last_usage.cpu_kernel_ms = static_cast<uint64_t>(cpu.TotalKernelTime.QuadPart / 10000);
            }
            // Peak committed memory (above) counts reservations the runtime
            // commits up front; the peak working set is the RAM it really used.
            PROCESS_MEMORY_COUNTERS counters{};counters.cb = sizeof(counters);
            if (K32GetProcessMemoryInfo(process.get(), &counters, sizeof(counters))) last_usage.peak_working_set = counters.PeakWorkingSetSize;
            FILETIME created{}, exited{}, kernel{}, user{};
            if (GetProcessTimes(process.get(), &created, &exited, &kernel, &user)) {
                auto ticks = [](FILETIME t) { return (static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
                last_usage.wall_ms = (ticks(exited) - ticks(created)) / 10000;
            }
        }
        drain->finish();
        if (stream) stream->finish();
        // In the app's log, so a report of an app that ran out of memory shows it.
        if (app && start_times) std::cerr << start_times->print(true);
        if (app)
            std::cerr << "ANDRODOS_APP_MEMORY limit_mb=" << limits.ProcessMemoryLimit / (1024 * 1024)
                      << " peak_mb=" << last_usage.peak_memory / (1024 * 1024)
                      << " peak_working_set_mb=" << last_usage.peak_working_set / (1024 * 1024) << "\n";
        if (diagnostics) {
            diagnostics->finish();
            std::cerr.write(diagnostics->bytes.data(), diagnostics->received);
            require(diagnostics->ok && !diagnostics->overflow, "Read bounded ART diagnostics");
        }
        if (app && ended_unanswered()) throw ClosedUnanswered{};
        if (exit_code != 0) throw std::runtime_error(std::string(profile ? "AppContainer" : "Positive control") + " child exit " + std::to_string(exit_code) + ": " + std::string(drain->bytes.data(), drain->received));
        require(drain->ok && !drain->overflow && drain->received == sizeof(ChildReport), "Read child report");
        ChildReport result{}; std::memcpy(&result, drain->bytes.data(), sizeof(result));
        if (result.protocol != ANDRODOS_PROBE_MAGIC) throw std::runtime_error("Invalid child report protocol");
        return result;
    } catch (...) {
        TerminateProcess(process.get(), 1); WaitForSingleObject(process.get(), 1000);
        if (drain) drain->finish();
        if (stream) stream->finish();
        if (diagnostics) {
            // Keep the bounded ART diagnostics of a failed or timed-out child.
            diagnostics->finish();
            std::cerr.write(diagnostics->bytes.data(), diagnostics->received);
        }
        throw;
    }
}

static void stage_palette_component(const fs::path& source, const fs::path& destination, const std::string& kind = "palette", size_t maximum = 4 * 1024 * 1024,
                                    const std::string* expected_sha256 = nullptr) {
    // Native components are trusted package inputs, snapshotted without write
    // sharing and staged read-only. They are never loaded in the controller.
    Handle input(CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!input) throw ElfError("Cannot stage " + kind + " component: " + narrow(source.filename().wstring()));
    BY_HANDLE_FILE_INFORMATION info{}; LARGE_INTEGER size{};
    if (!GetFileInformationByHandle(input.get(), &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
        !GetFileSizeEx(input.get(), &size) || size.QuadPart < 64 || static_cast<uint64_t>(size.QuadPart) > maximum)
        throw ElfError("Invalid trusted " + kind + " component (not a plain file, or its size): " + narrow(source.filename().wstring()));
    std::vector<char> bytes(static_cast<size_t>(size.QuadPart)); DWORD read = 0;
    if (!ReadFile(input.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read != bytes.size())
        throw ElfError("Cannot snapshot trusted palette component");
    if (expected_sha256) {
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
            throw ElfError("Cannot initialize trusted APK digest");
        std::array<UCHAR, 32> hash{};
        const auto status = BCryptHash(algorithm, nullptr, 0, reinterpret_cast<PUCHAR>(bytes.data()),
            static_cast<ULONG>(bytes.size()), hash.data(), static_cast<ULONG>(hash.size()));
        BCryptCloseAlgorithmProvider(algorithm, 0);
        if (status != 0) throw ElfError("Cannot hash trusted APK snapshot");
        std::string hex;
        for (auto byte : hash) { hex += "0123456789abcdef"[byte >> 4]; hex += "0123456789abcdef"[byte & 15]; }
        if (hex != *expected_sha256) throw ElfError("Trusted signed fixture APK digest mismatch");
    }
    std::ofstream output(destination, std::ios::binary);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!output) throw ElfError("Cannot write staged palette component");
}
#if !defined(ANDRODOS_ARM64)
// The WebView provider as the installed product ships it (docs/INSTALLER.md
// "WebView"): an AndroDos package (scripts/framework-windows-tests.py,
// write_provider_package), not an APK file. Its header names the package and
// pins the SHA-256 and size of the provider's signed package; an index of
// records (each entry's local header and data: classes.dex, resources.arsc,
// AndroidManifest.xml, res/..., then the APK signing block, the central
// directory and its end) covers its bytes in order. The engine checks the
// header, that the records cover exactly the pinned size, and the SHA-256 of
// what they make, and only then stages the provider package for the app
// (read-only, where the host package manager reads it), so the original
// PackageParser reads the same v2-signed bytes the build verified.
static void stage_provider_package(const fs::path& source, const fs::path& destination, std::ostream& log) {
    Handle input(CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!input) throw ElfError("Cannot open the WebView provider package");
    BY_HANDLE_FILE_INFORMATION info{}; LARGE_INTEGER size{};
    if (!GetFileInformationByHandle(input.get(), &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
        !GetFileSizeEx(input.get(), &size) || size.QuadPart < 64 || size.QuadPart > 64 * 1024 * 1024)
        throw ElfError("Invalid WebView provider package");
    std::vector<char> bytes(static_cast<size_t>(size.QuadPart)); DWORD read = 0;
    if (!ReadFile(input.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read != bytes.size())
        throw ElfError("Cannot read the WebView provider package");
    size_t at = 0;
    auto line = [&]() {
        const size_t end = static_cast<size_t>(std::find(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.end(), '\n') - bytes.begin());
        if (end >= bytes.size() || end - at > 4096) throw ElfError("Invalid WebView provider package header");
        std::string text(bytes.data() + at, end - at); at = end + 1; return text;
    };
    if (line() != "ANDRODOS-PACKAGE 1") throw ElfError("Not an AndroDos package");
    std::istringstream header(line());
    std::string key_package, package, key_output, output, key_bytes, key_sha, pinned, key_records;
    uint64_t total = 0, records = 0;
    header >> key_package >> package >> key_output >> output >> key_bytes >> total >> key_sha >> pinned >> key_records >> records;
    if (!header || key_package != "package" || package != "com.androdos.webview" || key_output != "output" || output != "AndroDosWebView.apk" ||
        key_bytes != "bytes" || key_sha != "sha256" || key_records != "records" || pinned.size() != 64 ||
        pinned.find_first_not_of("0123456789abcdef") != std::string::npos || records == 0 || records > 100000 || total == 0)
        throw ElfError("Invalid WebView provider package header");
    uint64_t covered = 0;
    for (uint64_t i = 0; i < records; ++i) {
        std::istringstream record(line()); uint64_t length = 0; std::string name;
        record >> length >> name;
        if (!record || name.empty() || length > total - covered) throw ElfError("Invalid WebView provider package record");
        covered += length;
    }
    if (covered != total || bytes.size() - at != total) throw ElfError("The WebView provider package records do not cover its pinned size");
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
        throw ElfError("Cannot initialize the provider package digest");
    std::array<UCHAR, 32> hash{};
    const auto status = BCryptHash(algorithm, nullptr, 0, reinterpret_cast<PUCHAR>(bytes.data() + at),
        static_cast<ULONG>(total), hash.data(), static_cast<ULONG>(hash.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status != 0) throw ElfError("Cannot hash the WebView provider package");
    std::string hex;
    for (auto byte : hash) { hex += "0123456789abcdef"[byte >> 4]; hex += "0123456789abcdef"[byte & 15]; }
    if (hex != pinned) throw ElfError("WebView provider package digest mismatch");
    std::ofstream staged(destination, std::ios::binary);
    staged.write(bytes.data() + at, static_cast<std::streamsize>(total));
    if (!staged) throw ElfError("Cannot stage the WebView provider package");
    log << "ANDRODOS_WEBVIEW_PROVIDER_PACKAGE staged package=" << package << " records=" << records
              << " bytes=" << total << " sha256=" << hex << "\n";
}
// The ART runtime, Framework and host services staged read-only for one
// AppContainer SID (the fixture runner and run-app). Returns whether the
// resource JNI provider was staged.
static bool stage_art_runtime(const fs::path& source, const fs::path& runtime, const std::wstring& user, const std::wstring& app,
                              const std::wstring& framework_input, const std::string& framework_sha256, std::ostream& log = std::cerr) {
    const bool framework_probe = !framework_input.empty();
    // The files are copied side by side, once the folders are there (the end of this).
    std::vector<std::function<void()>> copies;
    const auto stage = [&](const fs::path& from, const fs::path& to, const std::string& kind, size_t maximum, const std::string* sha256 = nullptr) {
        copies.push_back([=, &user, &app, pinned = sha256 ? *sha256 : std::string()] {
            stage_palette_component(from, to, kind, maximum, pinned.empty() ? nullptr : &pinned);
            set_acl(to, user, {app}, false, false);
        });
    };
    fs::create_directories(runtime / L"boot"); fs::create_directories(runtime / L"icu");
    fs::create_directories(runtime / L"i18n/etc/icu"); fs::create_directories(runtime / L"tzdata");
    for (const auto& directory : {runtime, runtime / L"boot", runtime / L"icu", runtime / L"i18n", runtime / L"i18n/etc", runtime / L"i18n/etc/icu", runtime / L"tzdata"})
        set_acl(directory, user, {app}, false, true);
    const auto exe = runtime / L"AndroDos.Engine.exe";
    fs::copy_file(executable_path(), exe); set_acl(exe, user, {app}, false, false);
    std::vector<fs::path> files = {L"AndroDosArtVm.dll", L"AndroDos.ArtPalette.System.dll",
        L"AndroDosIcu.dll", L"AndroDosNativeHelper.dll", L"libicu_jni.so", L"libjavacore.so", L"libopenjdk.so",
        L"boot/core-oj.jar", L"boot/core-libart.jar", L"boot/okhttp.jar", L"boot/bouncycastle.jar",
        L"boot/apache-xml.jar", L"boot/core-icu4j.jar", L"boot/conscrypt.jar", L"icu/icudt76l.dat"};
    for (const auto& relative : files) {
        stage(source / relative, runtime / relative, "ART bootstrap", 64 * 1024 * 1024);
    }
    // ICU4J's original AndroidDataFiles loader uses the module layout, while
    // native ICU retains its existing pinned common-data path. Stage identical
    // verified source data for both consumers with read-only AppContainer ACLs.
    stage(source / L"icu/icudt76l.dat", runtime / L"i18n/etc/icu/icudt76l.dat", "ICU Java module data", 64 * 1024 * 1024);
    if (framework_probe) {
        stage(framework_input, runtime / L"boot/framework.jar", "Framework candidate", 128 * 1024 * 1024, &framework_sha256);
    }
    // Host services jar: source-built from art/framework/host, its hash checked by
    // the qualification script against the host build report before staging.
    if (framework_probe && fs::is_regular_file(source / L"boot/androdos-host.jar")) {
        stage(source / L"boot/androdos-host.jar", runtime / L"boot/androdos-host.jar", "AndroDos host services", 16 * 1024 * 1024);
    }
    // org.apache.http.legacy (scripts/apache-http-build.py): a shared library
    // of apps for API 27 and older and of those that name it, not a boot jar.
    if (framework_probe && fs::is_regular_file(source / L"boot/org.apache.http.legacy.jar")) {
        for (const auto& directory : {runtime / L"system", runtime / L"system/framework"}) {
            fs::create_directories(directory); set_acl(directory, user, {app}, false, true);
        }
        stage(source / L"boot/org.apache.http.legacy.jar", runtime / L"system/framework/org.apache.http.legacy.jar",
            "Apache HTTP library", 4 * 1024 * 1024);
    }
    // Android's calendar provider (scripts/calendar-provider-build.py), which the
    // host gives a class loader of its own (CALENDAR-HOST.md), not a boot jar.
    if (framework_probe && fs::is_regular_file(source / L"boot/CalendarProvider.jar")) {
        for (const auto& directory : {runtime / L"system", runtime / L"system/framework"}) {
            fs::create_directories(directory); set_acl(directory, user, {app}, false, true);
        }
        stage(source / L"boot/CalendarProvider.jar", runtime / L"system/framework/CalendarProvider.jar",
            "calendar provider", 4 * 1024 * 1024);
    }
    const bool resource_probe = framework_probe && fs::is_regular_file(source / L"AndroDosFrameworkResources.dll");
    if (resource_probe) {
        const auto destination = runtime / L"AndroDosFrameworkResources.dll";
        stage(source / L"AndroDosFrameworkResources.dll", destination, "Framework resource JNI", 64 * 1024 * 1024);
    }
    // Android's time zone data (system/timezone, pinned by tzdata-inputs.lock.json),
    // as in the com.android.tzdata module: Java reads the folder of its data format's
    // version (TzDataSetVersion), bionic the tzdata beside it. Read-only for the app.
    if (fs::is_regular_file(source / L"etc/tz/tzdata")) {
        const auto tz = runtime / L"tzdata/etc/tz";
        for (const auto& directory : {runtime / L"tzdata/etc", tz, tz / L"versioned", tz / L"versioned/9"}) {
            fs::create_directories(directory); set_acl(directory, user, {app}, false, true);
        }
        for (const auto& name : {L"tzdata", L"tzlookup.xml", L"telephonylookup.xml"})
            stage(source / L"etc/tz" / name, tz / L"versioned/9" / name, "time zone data", 4 * 1024 * 1024);
        stage(source / L"etc/tz/tzdata", tz / L"tzdata", "time zone data", 4 * 1024 * 1024);
    }
    // Android's trusted CA certificates (system/ca-certificates, pinned by
    // cacerts-inputs.lock.json), where Conscrypt reads them
    // (ANDROID_ROOT/etc/security/cacerts, the app's ANDROID_ROOT being
    // /system: runtime/system/etc/security/cacerts): fixed-form names, bounded
    // sizes, read-only for the app. No other files of that directory are staged.
    if (fs::is_directory(source / L"etc/security/cacerts")) {
        for (const auto& directory : {runtime / L"system", runtime / L"system/etc", runtime / L"system/etc/security",
                runtime / L"system/etc/security/cacerts"}) {
            fs::create_directories(directory); set_acl(directory, user, {app}, false, true);
        }
        size_t count = 0;
        for (const auto& item : fs::directory_iterator(source / L"etc/security/cacerts")) {
            const auto name = item.path().filename().wstring();
            const bool form = name.size() == 10 && name[8] == L'.' && name[9] >= L'0' && name[9] <= L'9' &&
                std::all_of(name.begin(), name.begin() + 8, [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'); });
            if (!form || !item.is_regular_file() || item.is_symlink() || ++count > 512)
                throw std::runtime_error("Unexpected CA certificate store entry");
            const auto target = runtime / L"system/etc/security/cacerts" / name;
            stage(item.path(), target, "CA certificate", 64 * 1024);
        }
    }
    // The numbers of blocked sites' names (docs/SITES.md), beside the module that reads them.
    if (fs::exists(source / L"etc/sites/sites.bin")) stage(source / L"etc/sites/sites.bin", runtime / L"sites.bin", "list of sites", 16 * 1024 * 1024);
    // Android's alarm, ringtone, notification and camera sounds (frameworks/base
    // data/sounds, pinned by sounds-inputs.lock.json), where a device has them:
    // /system/media/audio (SOUNDS-HOST.md). Plain names, read-only for the app.
    if (fs::is_directory(source / L"media/audio")) {
        for (const auto& directory : {runtime / L"system", runtime / L"system/media", runtime / L"system/media/audio"}) {
            fs::create_directories(directory); set_acl(directory, user, {app}, false, true);
        }
        size_t count = 0;
        for (const auto* kind : {L"alarms", L"ringtones", L"notifications", L"ui"}) {
            const auto from = source / L"media/audio" / kind, to = runtime / L"system/media/audio" / kind;
            if (!fs::is_directory(from)) continue;
            fs::create_directories(to); set_acl(to, user, {app}, false, true);
            for (const auto& item : fs::directory_iterator(from)) {
                const auto name = item.path().filename().wstring();
                const bool form = name.size() > 4 && name.size() <= 64 && name.ends_with(L".ogg") &&
                    std::all_of(name.begin(), name.end() - 4, [](wchar_t c) {
                        return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_'; });
                if (!form || !item.is_regular_file() || item.is_symlink() || ++count > 64)
                    throw std::runtime_error("Unexpected system sound entry");
                stage(item.path(), to / name, "system sound", 1024 * 1024);
            }
        }
    }
    // A5 GPU path (art/framework/GPU-HOST.md): ANGLE's libEGL and libGLESv2,
    // built from the pinned Chromium source, beside the resource provider that
    // loads them (only with ANDRODOS_GPU). They load D3D11/DXGI from System32.
    if (resource_probe && fs::is_regular_file(source / L"libEGL.dll") && fs::is_regular_file(source / L"libGLESv2.dll")) {
        for (const auto& relative : {L"libEGL.dll", L"libGLESv2.dll"}) {
            stage(source / relative, runtime / relative, "ANGLE", 32 * 1024 * 1024);
        }
    }
    // Conscrypt's JNI (original BoringSSL and libjavacrypto, built by
    // scripts/conscrypt-windows-build.py): System.loadLibrary("javacrypto")
    // resolves to this file beside the engine.
    if (resource_probe && fs::is_regular_file(source / L"libjavacrypto.so")) {
        stage(source / L"libjavacrypto.so", runtime / L"libjavacrypto.so", "Conscrypt JNI", 64 * 1024 * 1024);
    }
    // The original framework-connectivity JNI (android.net.NetworkUtils, built
    // by scripts/connectivity-windows-build.py): System.loadLibrary(
    // "framework-connectivity-jni") resolves to this file beside the engine.
    if (resource_probe && fs::is_regular_file(source / L"libframework-connectivity-jni.so")) {
        stage(source / L"libframework-connectivity-jni.so", runtime / L"libframework-connectivity-jni.so", "Connectivity JNI", 16 * 1024 * 1024);
    }
    // The media JNI (art/framework/MEDIA-HOST.md, milestone 2):
    // System.loadLibrary("media_jni") and ("soundpool") resolve to
    // libmedia_jni.so and libsoundpool.so beside the engine, which forward to
    // the media code of the resource provider.
    if (resource_probe && fs::is_regular_file(source / L"libmedia_jni.so")) {
        stage(source / L"libmedia_jni.so", runtime / L"libmedia_jni.so", "media JNI", 1024 * 1024);
    }
    if (resource_probe && fs::is_regular_file(source / L"libsoundpool.so")) {
        stage(source / L"libsoundpool.so", runtime / L"libsoundpool.so", "SoundPool JNI", 1024 * 1024);
    }
    // System.loadLibrary("audioeffect_jni") (android.media.audiofx): forwards
    // to the audio runtime of the resource provider.
    if (resource_probe && fs::is_regular_file(source / L"libaudioeffect_jni.so")) {
        stage(source / L"libaudioeffect_jni.so", runtime / L"libaudioeffect_jni.so", "AudioEffect JNI", 1024 * 1024);
    }
    // PDFium with the JNI of android.graphics.pdf (scripts/pdf-windows-build.py,
    // art/framework/PDF-HOST.md): System.loadLibrary("pdfclient") resolves to
    // this file beside the engine. It reads untrusted documents in the app's
    // own process, inside its AppContainer.
    if (resource_probe && fs::is_regular_file(source / L"libpdfclient.so")) {
        stage(source / L"libpdfclient.so", runtime / L"libpdfclient.so", "PDF JNI", 16 * 1024 * 1024);
    }
    // Explicit fixed-file mount for the trusted system-font diagnostic. No
    // directory traversal/copy or files chosen by untrusted APK metadata.
    if (resource_probe && fs::is_regular_file(source / L"system/etc/fonts.xml")) {
        for (const auto& directory : {runtime / L"system", runtime / L"system/etc", runtime / L"system/fonts"}) {
            fs::create_directories(directory); set_acl(directory, user, {app}, false, true);
        }
        std::vector<std::wstring> font_files{L"system/etc/fonts.xml", L"system/etc/font_fallback.xml"};
        for (const auto* font : {L"Roboto", L"RobotoMono", L"NotoSerif", L"NotoSansHebrew", L"NotoSansArabic", L"NotoSansEthiopic", L"NotoSansThai",
                L"NotoSansArmenian", L"NotoSansGeorgian", L"NotoSansDevanagari", L"NotoSansGujarati", L"NotoSansGurmukhi", L"NotoSansTamil",
                L"NotoSansMalayalam", L"NotoSansBengali", L"NotoSansTelugu", L"NotoSansKannada", L"NotoSansOriya", L"NotoSansSinhala",
                L"NotoSansKhmer", L"NotoSansLao", L"NotoSansMyanmar", L"NotoSansThaana", L"NotoSansCanadianAboriginal", L"NotoSansCherokee",
                L"NotoSansMongolian", L"NotoSansSyriac", L"NotoSansTifinagh", L"NotoSansNKo", L"NotoSansAdlam", L"NotoSansJavanese", L"NotoSansYi",
                L"NotoSerifTibetan", L"NotoSansSC", L"NotoSansKR", L"NotoSansSymbols", L"NotoSansSymbols2", L"NotoSansMath", L"NotoColorEmoji"}) {
            font_files.push_back(std::wstring(L"system/fonts/") + font + L".ttf");
            font_files.push_back(std::wstring(L"system/fonts/") + font + L"-OFL.txt");
        }
        for (const auto& relative : font_files) {
            stage(source / relative, runtime / relative, "system font profile", 24 * 1024 * 1024);
        }
    }
    // The WebView provider (art/framework/WEBVIEW-HOST.md), preinstalled as a
    // system app: its package (built from art/framework/webview/provider) and its
    // native library (the WebView2 bridge, built with the pinned SDK) with the
    // SDK's licence notice. Fixed files, read-only for the app; their hashes
    // are checked against their build reports before they reach the runtime
    // folder. The WebView2 runtime itself is Windows', never staged.
    // The provider comes as an AndroDos package (stage_provider_package), the
    // form the installed product ships; no APK file is shipped or read here.
    if (resource_probe && fs::is_regular_file(source / L"system/app/AndroDosWebView/AndroDosWebView.adpkg") &&
        fs::is_regular_file(source / L"system/app/AndroDosWebView/lib/x86_64/AndroDosWebView2.dll")) {
        for (const auto& directory : {runtime / L"system", runtime / L"system/app", runtime / L"system/app/AndroDosWebView",
                runtime / L"system/app/AndroDosWebView/lib", runtime / L"system/app/AndroDosWebView/lib/x86_64"}) {
            fs::create_directories(directory); set_acl(directory, user, {app}, false, true);
        }
        stage_provider_package(source / L"system/app/AndroDosWebView/AndroDosWebView.adpkg", runtime / L"system/app/AndroDosWebView/AndroDosWebView.apk", log);
        set_acl(runtime / L"system/app/AndroDosWebView/AndroDosWebView.apk", user, {app}, false, false);
        for (const auto& relative : {L"system/app/AndroDosWebView/lib/x86_64/AndroDosWebView2.dll",
                L"system/app/AndroDosWebView/NOTICE.WebView2-SDK.txt"}) {
            if (!fs::is_regular_file(source / relative)) continue;
            stage(source / relative, runtime / relative, "WebView provider", 16 * 1024 * 1024);
        }
    }
    // The original bionic system libraries (built from AOSP source, compared
    // with Google's): libm.so (art/framework/bionic-libm-inputs.lock.json) and
    // libz.so (bionic-libz-inputs.lock.json). Fixed files, each pinned by
    // hash, where app libraries that need them find them (/system/lib64).
    // A4 original libc (art/framework/bionic-libc-inputs.lock.json, NDK-HOST.md): libc.so and
    // libdl.so built from AOSP source, and the AndroDos loader glue ld-android.so
    // (art/windows/bionic/androdos_ld.cpp); used only with ANDRODOS_BIONIC_LIBC=original.
    static const struct { const wchar_t* file; const char* label; const char* sha256; size_t maximum; } bionic_libraries[] = {
        {L"system/lib64/libm.so", "original libm", "c58dcc43c272fe6cc01b83796a2d4c25792330cdb890fa2af1e9622624d336c2", 1024 * 1024},
        {L"system/lib64/libz.so", "original libz", "93ba88ed77a892c13c464e13c687c655a3ad5de159f9e7a424db7b091f47a96a", 1024 * 1024},
        {L"system/lib64/libc.so", "original libc", "4d86d48f2195a51721cd12b39cac1ff1075e61316c11e9423b9e2cf0a5ec2cb9", 4 * 1024 * 1024},
        {L"system/lib64/libdl.so", "original libdl", "61cf5e59d2870865977982c979821724401d3760f0118b6fa3a1a00a862f8689", 1024 * 1024},
        {L"system/lib64/libstdc++.so", "original libstdc++", "512eda7625c6b7be0b5ff352cc2675953038c36254397ac7c82bb7ad5e415c0f", 1024 * 1024},
        {L"system/lib64/ld-android.so", "AndroDos loader glue", "0da12e8a4abe0b413a01155b55fdb058d099a50658940d9cfd91c616d0111ea2", 1024 * 1024},
        // The same libraries for apps whose native code is arm64-v8a only (docs/ARM-TRANSLATION.md),
        // and liblog.so, which such an app needs as guest code (art/windows/bionic/arm64_log.c).
        {L"system/lib64/arm64/libm.so", "original libm for arm64", "74afad801c8529d3fb59b04d277ac90e91edf380c4eeab3cb97789bc6253a053", 1024 * 1024},
        {L"system/lib64/arm64/libz.so", "original libz for arm64", "ebc04b3f427f56f2163bafed3328d8ef20edffba337b1e836b1b25a8c3e118b4", 1024 * 1024},
        {L"system/lib64/arm64/libc.so", "original libc for arm64", "ab8de0b46c39edd00fc2a0b0158ff639699a8d49b1715ff5fc7d3f520e72fc7f", 4 * 1024 * 1024},
        {L"system/lib64/arm64/libdl.so", "original libdl for arm64", "15f924d0b6799f92db8fed61b459d04bf3c751b66d87ffe8da8ca4093a12d438", 1024 * 1024},
        {L"system/lib64/arm64/libstdc++.so", "original libstdc++ for arm64", "e96a53b410fbc5abf48c7c5366d3b8df099e21964bea73115b25044f6dc95d0e", 1024 * 1024},
        {L"system/lib64/arm64/liblog.so", "AndroDos liblog for arm64", "c2bcca67156d003617f19e522b8b3bf10a753888322e4a1f1adec519adc5f0d8", 1024 * 1024},
        {L"system/lib64/arm64/ld-android.so", "AndroDos loader glue for arm64", "42ac8aee49eaf4ed94bb7cb7d726399289822e24f47cb0c4d8195f00a12881de", 1024 * 1024},
        // And for apps that have 32-bit ARM code only (armeabi-v7a, armeabi).
        {L"system/lib64/arm/libm.so", "original libm for 32-bit ARM", "af130de94b5e20e2fb1ca818ee6b5843e7d7b4830fa9e8883804e45052d319a9", 1024 * 1024},
        {L"system/lib64/arm/libz.so", "original libz for 32-bit ARM", "fa74e09178149fd34707213478927e42a24ed7242270190a6b2022b63c118589", 1024 * 1024},
        {L"system/lib64/arm/libc.so", "original libc for 32-bit ARM", "770b5c9b7545b04c9eb6443fb7093b633ae155fc3323360e911d538bc22b9b60", 4 * 1024 * 1024},
        {L"system/lib64/arm/libdl.so", "original libdl for 32-bit ARM", "8285c875d0fd70ad4401e9a77fd7a4c9b0b4919f9f003e479b93ba1a90a4ba8c", 1024 * 1024},
        {L"system/lib64/arm/libstdc++.so", "original libstdc++ for 32-bit ARM", "0411c2a0f2f8dcb180625eecddb4305bfee6bce5f64e10cbfe20d0c9b79f4b1c", 1024 * 1024},
        {L"system/lib64/arm/liblog.so", "AndroDos liblog for 32-bit ARM", "392fb4ebb3e89012f8900a8c771ae012d83e5a5b514ff506944e4da805e09ca0", 1024 * 1024},
        {L"system/lib64/arm/ld-android.so", "AndroDos loader glue for 32-bit ARM", "820cdaf24ac10466572b86eb9fd53551318988615fae827a24724dfe50e6775e", 1024 * 1024},
    };
    // The translator of that code (art/windows/arm), which the VM's module loads for such an app only.
    if (resource_probe && fs::is_regular_file(source / L"AndroDosArm.dll")) {
        stage(source / L"AndroDosArm.dll", runtime / L"AndroDosArm.dll", "ARM translator", 32 * 1024 * 1024);
    }
    for (const auto& library : bionic_libraries) {
        if (!resource_probe || !fs::is_regular_file(source / library.file)) continue;
        const std::string pinned = library.sha256;
        for (const auto& directory : {runtime / L"system", runtime / L"system/lib64", (runtime / library.file).parent_path()}) {
            fs::create_directories(directory); set_acl(directory, user, {app}, false, true);
        }
        stage(source / library.file, runtime / library.file, library.label, library.maximum, &pinned);
    }
    run_parallel(copies.size(), [&](size_t i) { copies[i](); });
    return resource_probe;
}
// A6 M-b (art/windows/A6-PERFORMANCE.md): the boot image dex2oat.exe compiled on
// Windows for the product boot class path, staged read-only beside the boot jars
// in the run's runtime copy (boot/x86_64). Its manifest (boot/boot-image.sha256,
// written by scripts/art-boot-image-windows.py) names the SHA-256 of each boot
// jar it was compiled against, in boot class path order, and the SHA-256 and size
// of each of its 27 files (.art, .oat, .vdex per jar). Every staged jar must match
// (the Framework by the digest the caller verified), and every image file is
// hashed as it is copied. Anything missing or different: no image is staged, the
// reason is reported, and the app runs interpreted as before.
static const wchar_t* const boot_image_jars[] = {L"core-oj", L"core-libart", L"okhttp", L"bouncycastle",
    L"apache-xml", L"core-icu4j", L"conscrypt", L"framework", L"androdos-host"};
static std::string hex_digest(const std::array<UCHAR, 32>& hash) {
    std::string hex;
    for (auto byte : hash) { hex += "0123456789abcdef"[byte >> 4]; hex += "0123456789abcdef"[byte & 15]; }
    return hex;
}
// Copies `source` to `destination` (when not empty) and returns the SHA-256 of the
// bytes read; the file must be a regular file of at most `maximum` bytes.
static std::string copy_with_sha256(const fs::path& source, const fs::path& destination, uint64_t maximum, uint64_t* size_out) {
    Handle input(CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!input) throw std::runtime_error("cannot open " + narrow(source.filename().wstring()));
    BY_HANDLE_FILE_INFORMATION info{}; LARGE_INTEGER size{};
    if (!GetFileInformationByHandle(input.get(), &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
        !GetFileSizeEx(input.get(), &size) || size.QuadPart < 0 || static_cast<uint64_t>(size.QuadPart) > maximum)
        throw std::runtime_error("unexpected file " + narrow(source.filename().wstring()));
    BCRYPT_ALG_HANDLE algorithm = nullptr; BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
        throw std::runtime_error("cannot initialize SHA-256");
    struct Cleanup { BCRYPT_ALG_HANDLE a; BCRYPT_HASH_HANDLE* h;
        ~Cleanup() { if (*h) BCryptDestroyHash(*h); BCryptCloseAlgorithmProvider(a, 0); } } cleanup{algorithm, &hash};
    if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) != 0) throw std::runtime_error("cannot create SHA-256");
    std::ofstream output;
    if (!destination.empty()) {
        output.open(destination, std::ios::binary);
        if (!output) throw std::runtime_error("cannot write " + narrow(destination.filename().wstring()));
    }
    std::vector<char> buffer(4 * 1024 * 1024);
    uint64_t total = 0;
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(input.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
            throw std::runtime_error("cannot read " + narrow(source.filename().wstring()));
        if (read == 0) break;
        total += read;
        if (total > maximum || BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), read, 0) != 0)
            throw std::runtime_error("cannot hash " + narrow(source.filename().wstring()));
        if (!destination.empty() && !output.write(buffer.data(), read))
            throw std::runtime_error("cannot write " + narrow(destination.filename().wstring()));
    }
    if (total != static_cast<uint64_t>(size.QuadPart)) throw std::runtime_error("file changed while read");
    std::array<UCHAR, 32> digest{};
    if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) != 0) throw std::runtime_error("cannot finish SHA-256");
    if (size_out) *size_out = total;
    return hex_digest(digest);
}
static bool stage_boot_image(const fs::path& source, const fs::path& runtime, const std::wstring& user, const std::wstring& app,
                             const std::string& framework_sha256, std::ostream& log = std::cerr) {
    const auto manifest_path = source / L"boot/boot-image.sha256";
    if (!fs::is_regular_file(manifest_path)) {
        log << "ANDRODOS_BOOT_IMAGE_STAGE=absent\n";
        return false;
    }
    const auto directory = runtime / L"boot/x86_64";
    try {
        std::vector<std::string> lines;
        {
            std::ifstream input(manifest_path, std::ios::binary);
            std::string line;
            while (std::getline(input, line)) {
                if (lines.size() > 64 || line.size() > 200) throw std::runtime_error("oversized manifest");
                lines.push_back(line);
            }
        }
        const size_t jars = std::size(boot_image_jars);
        if (lines.size() != 1 + jars + 3 * jars || lines[0] != "androdos-boot-image 1") throw std::runtime_error("unexpected manifest");
        auto is_digest = [](const std::string& text) {
            return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
        };
        // The jars the image was compiled against: the staged copies, in boot class path order.
        for (size_t i = 0; i < jars; ++i) {
            const auto name = "boot/" + narrow(boot_image_jars[i]) + ".jar";
            const auto& line = lines[1 + i];
            const auto digest = line.size() == 4 + 64 + 1 + name.size() ? line.substr(4, 64) : std::string();
            if (line.compare(0, 4, "jar ") != 0 || !is_digest(digest) || line.substr(4 + 64) != " " + name)
                throw std::runtime_error("unexpected jar line " + std::to_string(1 + i));
            const auto staged = boot_image_jars[i] == std::wstring(L"framework") ? framework_sha256 :
                copy_with_sha256(runtime / L"boot" / (std::wstring(boot_image_jars[i]) + L".jar"), {}, 512ull << 20, nullptr);
            if (digest != staged) throw std::runtime_error("compiled against another " + name);
        }
        fs::create_directories(directory);
        set_acl(directory, user, {app}, false, true);
        struct File { std::wstring name; std::string sha256; uint64_t bytes; };
        std::vector<File> files;
        uint64_t total = 0;
        size_t index = 1 + jars;
        for (size_t i = 0; i < jars; ++i) {
            const std::wstring stem = i == 0 ? std::wstring(L"boot") : L"boot-" + std::wstring(boot_image_jars[i]);
            for (const wchar_t* extension : {L".art", L".oat", L".vdex"}) {
                const auto name = "boot/x86_64/" + narrow(stem + extension);
                const auto& line = lines[index++];
                // file <sha256> <bytes> <name>
                const auto space = line.find(' ', 5 + 64 + 1);
                if (line.compare(0, 5, "file ") != 0 || line.size() < 5 + 64 + 3 || line[5 + 64] != ' ' || space == std::string::npos ||
                    !is_digest(line.substr(5, 64)) || line.substr(space + 1) != name)
                    throw std::runtime_error("unexpected image line " + std::to_string(index - 1));
                const auto bytes_text = line.substr(5 + 64 + 1, space - (5 + 64 + 1));
                if (bytes_text.empty() || bytes_text.size() > 10 || !std::all_of(bytes_text.begin(), bytes_text.end(), [](char c) { return c >= '0' && c <= '9'; }))
                    throw std::runtime_error("unexpected size in line " + std::to_string(index - 1));
                files.push_back({stem + extension, line.substr(5, 64), std::stoull(bytes_text)});
                total += files.back().bytes;
            }
        }
        run_parallel(files.size(), [&](size_t i) {
            const auto target = directory / files[i].name;
            uint64_t size = 0;
            const auto digest = copy_with_sha256(source / L"boot/x86_64" / files[i].name, target, 256ull << 20, &size);
            set_acl(target, user, {app}, false, false);
            if (digest != files[i].sha256 || size != files[i].bytes) throw std::runtime_error("changed image file boot/x86_64/" + narrow(files[i].name));
        });
        log << "ANDRODOS_BOOT_IMAGE_STAGE=verified files=" << 3 * jars << " bytes=" << total << "\n";
        return true;
    } catch (const std::exception& error) {
        std::error_code ignored;
        fs::remove_all(directory, ignored);
        log << "ANDRODOS_BOOT_IMAGE_STAGE=rejected " << error.what() << "\n";
        return false;
    }
}
// System apps (art/framework/SYSTEM-APPS.md, M4): a folder laid out as the
// device's /system partition holds them (priv-app/<Name>/<apk>,
// app/<Name>/<apk>, etc/permissions, etc/sysconfig and
// etc/default-permissions XML files), and its manifest system-apps.sha256
// pins every file:
//   androdos-system-apps 1
//   file <sha256> <bytes> <path>
// Version 2 also names each package directory's package and Android user, for
// a process of its own (SYSTEM-APPS.md "Processes of their own"); "persistent":
// started with the first app, not when something first needs it:
//   package <name> <directory> <user> [persistent]
// The caller pins the manifest itself by its SHA-256 (as the Framework by
// its digest). The folder must hold exactly the listed files and the
// manifest: no other file, no link. Each file is copied read-only to the
// run's /system and hashed as it is copied; anything different refuses the
// run before the app starts. Which APK is a package and what it may do is
// decided in the app process by the original PackageParser and SystemConfig.
struct SystemManifest {
    struct Package { std::string name, directory; size_t user = 0; };
    struct User { std::string name, main; bool persistent = false; };  // `main`: its first package
    struct Entry { std::string sha256; uint64_t bytes; std::string path; uint64_t maximum; };
    std::vector<Package> packages;  // version 2 only
    std::vector<User> users;        // in the order of the packages; numbered from 1
    std::vector<Entry> entries;
    bool stays = false;  // they run without an app, and may start one ("stays" at a package)
};
static std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return text;
}
static std::vector<std::string> split_text(const std::string& text, char separator) {
    std::vector<std::string> parts;
    for (size_t at = 0;;) {
        const auto next = text.find(separator, at);
        parts.push_back(text.substr(at, next == std::string::npos ? std::string::npos : next - at));
        if (next == std::string::npos) return parts;
        at = next + 1;
    }
}
// A package-like name: an app id, or an Android user of system apps.
static bool package_name(const std::string& name, size_t longest) {
    return !name.empty() && name.size() <= longest && name.front() != '.' && name.back() != '.' && name.find("..") == std::string::npos &&
        std::all_of(name.begin(), name.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_'; });
}
static SystemManifest read_system_manifest(const fs::path& folder, const std::string& manifest_sha256) {
    auto is_digest = [](const std::string& text) {
        return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
    };
    auto plain = [](const std::string& name, const char* suffix) {
        const size_t n = std::strlen(suffix);
        return name.size() > n && name.size() <= 120 && name.front() != '.' && name.compare(name.size() - n, n, suffix) == 0 &&
            std::all_of(name.begin(), name.end(), [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'; });
    };
    if (!is_digest(manifest_sha256)) throw ElfError("Expected the SHA256 of the system apps manifest");
    const auto manifest_path = folder / L"system-apps.sha256";
    if (copy_with_sha256(manifest_path, {}, 64 * 1024, nullptr) != manifest_sha256)
        throw ElfError("System apps manifest digest mismatch");
    std::vector<std::string> lines;
    {
        std::ifstream input(manifest_path, std::ios::binary);
        std::string line;
        while (std::getline(input, line)) {
            if (lines.size() > 257 || line.size() > 300) throw ElfError("Oversized system apps manifest");
            lines.push_back(line);
        }
    }
    const bool processes = !lines.empty() && lines[0] == "androdos-system-apps 2";
    if (lines.size() < 2 || (!processes && lines[0] != "androdos-system-apps 1")) throw ElfError("Unexpected system apps manifest");
    SystemManifest manifest;
    std::set<std::string> listed, names, directories, holding;
    for (size_t i = 1; i < lines.size(); ++i) {
        const auto& line = lines[i];
        if (processes && line.compare(0, 8, "package ") == 0) {
            const auto words = split_text(line, ' ');
            const auto parts = words.size() > 2 ? split_text(words[2], '/') : std::vector<std::string>{};
            if (!manifest.entries.empty() || (words.size() != 4 && !(words.size() == 5 && (words[4] == "persistent" || words[4] == "stays"))) ||
                !package_name(words[1], 120) || !package_name(words[3], 48) || parts.size() != 2 ||
                (parts[0] != "priv-app" && parts[0] != "app") || !plain(parts[1], ""))
                throw ElfError("Unexpected system apps manifest line " + std::to_string(i));
            if (!names.insert(words[1]).second || !directories.insert(lower(words[2])).second)
                throw ElfError("System package listed twice: " + words[1]);
            size_t user = 0;
            while (user < manifest.users.size() && manifest.users[user].name != words[3]) {
                if (lower(manifest.users[user].name) == lower(words[3])) throw ElfError("Two system users named " + words[3]);
                ++user;
            }
            if (user == manifest.users.size()) manifest.users.push_back({words[3], words[1]});
            if (manifest.users.size() > 90) throw ElfError("Too many system users");
            manifest.users[user].persistent |= words.size() == 5;
            manifest.stays |= words.size() == 5 && words[4] == "stays";
            manifest.packages.push_back({words[1], words[2], user + 1});
            continue;
        }
        const auto space = line.size() > 5 + 64 + 1 ? line.find(' ', 5 + 64 + 1) : std::string::npos;
        if (line.compare(0, 5, "file ") != 0 || line.size() < 5 + 64 + 3 || line[5 + 64] != ' ' || space == std::string::npos ||
            !is_digest(line.substr(5, 64)))
            throw ElfError("Unexpected system apps manifest line " + std::to_string(i));
        const auto bytes_text = line.substr(5 + 64 + 1, space - (5 + 64 + 1));
        if (bytes_text.empty() || bytes_text.size() > 10 || !std::all_of(bytes_text.begin(), bytes_text.end(), [](char c) { return c >= '0' && c <= '9'; }))
            throw ElfError("Unexpected size in system apps manifest line " + std::to_string(i));
        const auto path = line.substr(space + 1);
        const auto parts = split_text(path, '/');
        uint64_t maximum = 0;
        if (parts.size() == 3 && (parts[0] == "priv-app" || parts[0] == "app") && plain(parts[1], "") && plain(parts[2], ".apk")) {
            maximum = 512ull << 20;
            const auto directory = lower(parts[0] + "/" + parts[1]);
            if (processes && !directories.count(directory)) throw ElfError("System apps directory without a package: " + parts[1]);
            holding.insert(directory);
        } else if (parts.size() == 3 && parts[0] == "etc" && (parts[1] == "permissions" || parts[1] == "sysconfig" ||
                 parts[1] == "default-permissions") && plain(parts[2], ".xml"))
            maximum = 1ull << 20;
        // The settings microG starts with, which the manager writes (MICROG-HOST.md).
        else if (path == "etc/microg.xml") maximum = 64ull << 10;
        if (!maximum) throw ElfError("Unexpected system apps path: " + path);
        if (!listed.insert(lower(path)).second) throw ElfError("System apps path listed twice: " + path);
        manifest.entries.push_back({line.substr(5, 64), std::stoull(bytes_text), path, maximum});
    }
    if (processes && (manifest.packages.empty() || holding.size() != directories.size())) throw ElfError("System package without an APK");
    for (const auto& entry : manifest.entries)
        if (!fs::is_regular_file(folder / fs::path(widen(entry.path)))) throw ElfError("Missing system apps file: " + entry.path);
    // Exactly the listed files and the manifest: no other file, no link.
    for (auto it = fs::recursive_directory_iterator(folder); it != fs::recursive_directory_iterator(); ++it) {
        if (it->is_symlink()) throw ElfError("Link in the system apps folder");
        if (it->is_directory()) continue;
        if (!it->is_regular_file()) throw ElfError("Unexpected entry in the system apps folder");
        const auto relative = it->path().lexically_relative(folder).generic_string();
        if (relative == "system-apps.sha256") continue;
        if (!listed.count(lower(relative))) throw ElfError("Unlisted file in the system apps folder: " + narrow(it->path().filename().wstring()));
    }
    return manifest;
}
static size_t stage_system_apps(const fs::path& folder, const SystemManifest& manifest, const std::string& manifest_sha256, const fs::path& runtime,
                                const std::wstring& user, const std::wstring& app, std::ostream& log = std::cerr) {
    const auto system_root = runtime / L"system";
    if (!fs::is_directory(system_root)) { fs::create_directory(system_root); set_acl(system_root, user, {app}, false, true); }
    if (!manifest.users.empty()) {
        // Which directory is whose, for the process that installs them (HostSystemApps).
        const auto target = system_root / L"system-apps.sha256";
        if (copy_with_sha256(folder / L"system-apps.sha256", target, 64 * 1024, nullptr) != manifest_sha256)
            throw ElfError("System apps manifest digest mismatch");
        set_acl(target, user, {app}, false, false);
    }
    uint64_t total = 0;
    for (const auto& entry : manifest.entries) {
        const auto target = system_root / fs::path(widen(entry.path));
        if (fs::exists(target)) throw ElfError("System apps path already staged: " + entry.path);
        auto directory = system_root;
        for (const auto& part : target.parent_path().lexically_relative(system_root)) {
            directory /= part;
            if (!fs::is_directory(directory)) { fs::create_directory(directory); set_acl(directory, user, {app}, false, true); }
        }
        total += entry.bytes;
    }
    run_parallel(manifest.entries.size(), [&](size_t i) {
        const auto& entry = manifest.entries[i];
        const auto target = system_root / fs::path(widen(entry.path));
        uint64_t size = 0;
        const auto digest = copy_with_sha256(folder / fs::path(widen(entry.path)), target, entry.maximum, &size);
        set_acl(target, user, {app}, false, false);
        if (digest != entry.sha256 || size != entry.bytes) throw ElfError("Changed system apps file: " + entry.path);
    });
    // Their native libraries, beside the APK as on a device's /system: also for an app that loads a package's code.
    size_t libraries = 0;
    for (const auto& entry : manifest.entries) {
        if (entry.path.compare(entry.path.size() - 4, 4, ".apk") != 0) continue;
        const auto apk = system_root / fs::path(widen(entry.path));
        libraries += unpack_apk_libraries(apk, "x86_64", [&](const std::string& name, const std::vector<uint8_t>& bytes) {
            auto directory = apk.parent_path();
            for (const auto* part : {L"lib", L"x86_64"}) {
                directory /= part;
                if (!fs::is_directory(directory)) { fs::create_directory(directory); set_acl(directory, user, {app}, false, true); }
            }
            const auto target = directory / fs::path(widen(name));
            if (fs::exists(target)) throw ElfError("A library in two APKs of a system app: " + name);
            {
                std::ofstream file(target, std::ios::binary);
                if (!file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())) || !file.flush()) throw ElfError("Cannot write a system app's library: " + name);
            }
            set_acl(target, user, {app}, false, false);
        });
    }
    log << "ANDRODOS_SYSTEM_APPS_STAGED files=" << manifest.entries.size() << " bytes=" << total << " libraries=" << libraries << " manifest=" << manifest_sha256;
    if (!manifest.users.empty()) log << " users=" << manifest.users.size();
    log << "\n";
    return manifest.entries.size();
}
#endif
int art_java_test(const std::wstring& runtime_input, const std::wstring& apk_input,
                  const std::string& expected_sha256, const std::wstring& framework_input,
                  const std::string& framework_sha256) {
#if defined(ANDRODOS_ARM64)
    (void)runtime_input; (void)apk_input; (void)expected_sha256; (void)framework_input; (void)framework_sha256;
    throw ElfError("The ART Java bootstrap profile requires Windows x64");
#else
    if (expected_sha256.size() != 64 || !std::all_of(expected_sha256.begin(), expected_sha256.end(),
            [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
        throw ElfError("Expected the SHA256 of the officially verified signed test APK");
    const bool framework_probe = !framework_input.empty();
    if (framework_probe && (framework_sha256.size() != 64 || !std::all_of(framework_sha256.begin(), framework_sha256.end(),
            [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); })))
        throw ElfError("Expected the SHA256 of the audited Framework candidate");
    const auto source = fs::absolute(runtime_input);
    const auto root = fs::temp_directory_path() / (L"AndroDos ART שלום " + random_id());
    fs::create_directories(root);
    struct Workspace { fs::path root; ~Workspace() { std::error_code error; fs::remove_all(root, error); } } workspace{root};
    Profile first, second;
    const auto user = user_sid(), a = sid_text(first.sid), b = sid_text(second.sid);
    const auto runtime = root / L"runtime", data = root / L"first", other = root / L"second";
    // Synthetic directory controls belong only to this trusted-fixture runner.
    const auto listing_empty = runtime / L"tzdata/androdos-directory-fixture-שלום";
    const auto listing_denied = runtime / L"tzdata/denied-directory-fixture";
    fs::create_directories(runtime / L"tzdata");
    fs::create_directories(listing_empty); fs::create_directories(listing_denied);
    { std::ofstream file(listing_denied / L"canary.txt"); file << "AndroDos synthetic listing canary"; }
    fs::create_directories(data); fs::create_directories(other);
    set_acl(root, user, {a, b}, false, true);
    set_acl(data, user, {a}, true, true); set_acl(other, user, {b}, true, true);
    const bool resource_probe = stage_art_runtime(source, runtime, user, a, framework_input, framework_sha256);
    set_acl(listing_empty, user, {a}, false, true);
    set_acl(listing_denied, user, {}, false, true);
    set_acl(listing_denied / L"canary.txt", user, {}, false, false);
    const auto exe = runtime / L"AndroDos.Engine.exe";
    const auto apk = runtime / L"fixture.apk";
    stage_palette_component(apk_input, apk, "signed Java fixture", 64 * 1024 * 1024, &expected_sha256);
    set_acl(apk, user, {a}, false, false);
    const auto host = root / L"host-canary.txt", peer = other / L"peer-canary.txt", own = data / L"own.txt";
    { std::ofstream file(host); file << "AndroDos synthetic ART host canary"; }
    { std::ofstream file(peer); file << "AndroDos synthetic ART peer canary"; }
    set_acl(host, user, {}, false, false); set_acl(peer, user, {b}, true, false);
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle unlisted(CreateFileW(host.c_str(), GENERIC_READ, FILE_SHARE_READ, &inheritable, OPEN_EXISTING, 0, nullptr));
    require(static_cast<bool>(unlisted), "Create ART unlisted handle control");
    const auto control = run_child(exe, apk, own, host, peer, nullptr, unlisted.get());
    // A3 (ANDRODOS_ACTIVITY_HOST=3): the app runs twice in the same
    // AppContainer profile over the same data directory. The first run (the
    // window and input checks) saves state; the second checks it restored.
    wchar_t persistence[2]{};
    const bool persistence_check = framework_probe && GetEnvironmentVariableW(L"ANDRODOS_ACTIVITY_HOST", persistence, 2) == 1 && persistence[0] == L'3';
    bool first_run_passed = true;
    if (persistence_check) {
        activity_mode_override = L'2';
        const auto saving = run_child(exe, apk, own, host, peer, &first, unlisted.get(), false, true);
        first_run_passed = saving.appcontainer == 1 && saving.framework.vm_destroyed == 1 && saving.framework.lifecycle_called == 1 && saving.framework.failure_line == 0;
        std::cerr << "ANDRODOS_PERSISTENCE_FIRST_RUN=" << (first_run_passed ? "passed" : "failed") << "\n";
        activity_mode_override = L'3';
    }
    const auto report = run_child(exe, apk, own, host, peer, &first, unlisted.get(), false, true);
    activity_mode_override = 0;
    if (framework_probe) {
        const auto& f = report.framework;
        const bool passed = control.appcontainer == 0 && control.result.host_read > 0 && control.result.peer_read > 0 &&
            control.unlisted_handle_exposed == 1 && report.appcontainer == 1 && report.sid_match == 1 &&
            report.unlisted_handle_exposed == 0 && report.secret_environment_exposed == 0 &&
            report.result.host_read == -ERROR_ACCESS_DENIED && report.result.peer_read == -ERROR_ACCESS_DENIED &&
            f.version == ADR_FRAMEWORK_PROBE_VERSION && f.appcontainer == 1 && f.vm_created == 1 &&
            f.activity_class_resolved == 1 && f.apk_class_resolved == 1 && f.activity_constructed == 1 && f.vm_destroyed == 1 && f.failure_line == 0 &&
            first_run_passed;
        first.remove(); second.remove(); unlisted.reset(); fs::remove_all(root);
        std::cout << "{\"passed\":" << (passed ? "true" : "false") << ",\"component_probe\":true,\"windows_runtime\":true,\"architecture\":\"x64\""
            << ",\"independent_engine\":true,\"uses_external_compatibility_engine\":false,\"appcontainer\":" << report.appcontainer
            << ",\"sid_verified_by_parent\":true,\"host_read\":" << report.result.host_read << ",\"peer_read\":" << report.result.peer_read
            << ",\"unlisted_handle_exposed\":" << report.unlisted_handle_exposed
            << ",\"vm_created\":" << (f.vm_created ? "true" : "false") << ",\"activity_class_resolved\":" << (f.activity_class_resolved ? "true" : "false")
            << ",\"apk_class_resolved\":" << (f.apk_class_resolved ? "true" : "false") << ",\"activity_constructed\":" << (f.activity_constructed ? "true" : "false")
            << ",\"vm_destroyed\":" << (f.vm_destroyed ? "true" : "false")
            << ",\"renderer_threads\":" << f.renderer_threads
            << ",\"resources_checked\":" << (resource_probe ? "true" : "false")
            << ",\"lifecycle_called\":" << (f.lifecycle_called ? "true" : "false")
            << ",\"ui_verified\":" << (f.ui_verified ? "true" : "false")
            << ",\"ordinary_apk_supported\":false,\"google_services_supported\":false}\n";
        return passed ? 0 : 1;
    }
    const auto& vm = report.art_vm;
    const bool passed = control.appcontainer == 0 && control.result.host_read > 0 && control.result.peer_read > 0 &&
        control.unlisted_handle_exposed == 1 && report.appcontainer == 1 && report.sid_match == 1 &&
        report.unlisted_handle_exposed == 0 && report.secret_environment_exposed == 0 &&
        report.result.host_read == -ERROR_ACCESS_DENIED && report.result.peer_read == -ERROR_ACCESS_DENIED &&
        vm.version == ADR_VM_TEST_VERSION && vm.appcontainer == 1 && vm.vm_created == 1 && vm.java_executed == 1 &&
        vm.answer == 42 && vm.add_cases == 4 && vm.array_hash_checked == 1 && vm.java_exception_checked == 1 &&
        vm.non_instantiable_cases == 2 && vm.allocated_bytes == 33554432 && vm.gc_requested == 1 &&
        vm.vm_destroyed == 1 && vm.failure_line == 0;
    first.remove(); second.remove(); unlisted.reset(); fs::remove_all(root);
    std::cout << "{\"passed\":" << (passed ? "true" : "false")
        << ",\"windows_runtime\":true,\"architecture\":\"x64\",\"independent_engine\":true"
        << ",\"uses_external_compatibility_engine\":false,\"trusted_signed_fixture_only\":true"
        << ",\"apk_sha256\":\"" << expected_sha256 << "\",\"appcontainer\":" << report.appcontainer
        << ",\"sid_verified_by_parent\":true,\"host_read\":" << report.result.host_read
        << ",\"peer_read\":" << report.result.peer_read << ",\"unlisted_handle_exposed\":" << report.unlisted_handle_exposed
        << ",\"vm_created\":" << (vm.vm_created ? "true" : "false")
        << ",\"java_executed\":" << (vm.java_executed ? "true" : "false")
        << ",\"answer\":" << vm.answer << ",\"dynamic_add_cases\":" << vm.add_cases
        << ",\"array_hash_checked\":" << (vm.array_hash_checked ? "true" : "false")
        << ",\"java_exception_checked\":" << (vm.java_exception_checked ? "true" : "false")
        << ",\"jni_non_instantiable_cases\":" << vm.non_instantiable_cases
        << ",\"allocated_bytes\":" << vm.allocated_bytes << ",\"gc_requested\":" << (vm.gc_requested ? "true" : "false")
        << ",\"vm_destroyed\":" << (vm.vm_destroyed ? "true" : "false")
        << ",\"android_activity_started\":false,\"google_services_supported\":false}\n";
    return passed ? 0 : 1;
#endif
}

// A6 M1/M-a (art/windows/A6-PERFORMANCE.md): a fixture jar and the odex dex2oat.exe
// compiled for it on Windows are staged read-only beside the engine-owned runtime,
// with their SHA-256 checked, as is a copy whose odex lacks the thread-register key.
// The AppContainer worker loads both and runs the compiled code without -Xint.
int art_compiled_test(const std::wstring& runtime_input, const std::wstring& compiled_input,
                      const std::string& jar_sha256, const std::string& odex_sha256,
                      const std::string& keyless_odex_sha256) {
#if defined(ANDRODOS_ARM64)
    (void)runtime_input; (void)compiled_input; (void)jar_sha256; (void)odex_sha256; (void)keyless_odex_sha256;
    throw ElfError("Compiled ART code requires Windows x64");
#else
    for (const auto* digest : {&jar_sha256, &odex_sha256, &keyless_odex_sha256})
        if (digest->size() != 64 || !std::all_of(digest->begin(), digest->end(),
                [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
            throw ElfError("Expected the SHA256 of the fixture jar and of both odex files");
    const auto source = fs::absolute(runtime_input), compiled = fs::absolute(compiled_input);
    const auto root = fs::temp_directory_path() / (L"AndroDos ART compiled " + random_id());
    fs::create_directories(root);
    struct Workspace { fs::path root; ~Workspace() { std::error_code error; fs::remove_all(root, error); } } workspace{root};
    Profile first, second;
    const auto user = user_sid(), a = sid_text(first.sid), b = sid_text(second.sid);
    const auto runtime = root / L"runtime", data = root / L"first", other = root / L"second";
    fs::create_directories(runtime / L"tzdata");
    fs::create_directories(data); fs::create_directories(other);
    set_acl(root, user, {a, b}, false, true);
    set_acl(data, user, {a}, true, true); set_acl(other, user, {b}, true, true);
    stage_art_runtime(source, runtime, user, a, L"", "");
    // Engine-owned, read-only for the app: never in its writable data.
    fs::create_directories(runtime / L"oat/x86_64");
    for (const auto& directory : {runtime / L"oat", runtime / L"oat/x86_64"}) set_acl(directory, user, {a}, false, true);
    const std::vector<std::tuple<fs::path, fs::path, const std::string*>> files = {
        {L"compiled-fixture.jar", L"compiled-fixture.jar", &jar_sha256},
        {L"compiled-fixture.jar", L"keyless-fixture.jar", &jar_sha256},
        {L"oat/x86_64/compiled-fixture.odex", L"oat/x86_64/compiled-fixture.odex", &odex_sha256},
        {L"oat/x86_64/compiled-fixture.vdex", L"oat/x86_64/compiled-fixture.vdex", nullptr},
        {L"oat/x86_64/keyless-fixture.odex", L"oat/x86_64/keyless-fixture.odex", &keyless_odex_sha256},
        {L"oat/x86_64/keyless-fixture.vdex", L"oat/x86_64/keyless-fixture.vdex", nullptr}};
    for (const auto& [from, to, digest] : files) {
        stage_palette_component(compiled / from, runtime / to, "compiled ART fixture", 64 * 1024 * 1024, digest);
        set_acl(runtime / to, user, {a}, false, false);
    }
    const auto exe = runtime / L"AndroDos.Engine.exe";
    const auto guest = runtime / L"compiled-fixture.jar";
    const auto host = root / L"host-canary.txt", peer = other / L"peer-canary.txt", own = data / L"own.txt";
    { std::ofstream file(host); file << "AndroDos synthetic ART host canary"; }
    { std::ofstream file(peer); file << "AndroDos synthetic ART peer canary"; }
    set_acl(host, user, {}, false, false); set_acl(peer, user, {b}, true, false);
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle unlisted(CreateFileW(host.c_str(), GENERIC_READ, FILE_SHARE_READ, &inheritable, OPEN_EXISTING, 0, nullptr));
    require(static_cast<bool>(unlisted), "Create ART unlisted handle control");
    compiled_test_mode = true;
    const auto report = run_child(exe, guest, own, host, peer, &first, unlisted.get(), false, true);
    compiled_test_mode = false;
    const auto& c = report.compiled;
    const bool passed = report.appcontainer == 1 && report.sid_match == 1 && report.unlisted_handle_exposed == 0 &&
        report.secret_environment_exposed == 0 && report.result.host_read == -ERROR_ACCESS_DENIED &&
        report.result.peer_read == -ERROR_ACCESS_DENIED && c.version == ADR_COMPILED_TEST_VERSION &&
        c.appcontainer == 1 && c.vm_created == 1 && c.vm_destroyed == 1 && c.failure_line == 0 &&
        c.compiled_methods == 4 && c.reference_interpreted == 4 && c.checksum_cases == 5 && c.suspend_rounds > 0 &&
        c.null_pointer_caught == 1 && c.stack_overflow_depth > 1000 && c.reference_overflow_depth > 0 &&
        c.keyless_refused == 1 && c.compiled_odex_opened == 1 && c.checksum_code_bytes > 0;
    first.remove(); second.remove(); unlisted.reset(); fs::remove_all(root);
    std::cout << "{\"passed\":" << (passed ? "true" : "false") << ",\"windows_runtime\":true,\"architecture\":\"x64\""
        << ",\"appcontainer\":" << report.appcontainer << ",\"sid_verified_by_parent\":true"
        << ",\"host_read\":" << report.result.host_read << ",\"peer_read\":" << report.result.peer_read
        << ",\"unlisted_handle_exposed\":" << report.unlisted_handle_exposed
        << ",\"vm_created\":" << c.vm_created << ",\"vm_destroyed\":" << c.vm_destroyed
        << ",\"compiled_methods\":" << c.compiled_methods << ",\"reference_interpreted\":" << c.reference_interpreted
        << ",\"checksum_cases\":" << c.checksum_cases << ",\"null_pointer_caught\":" << c.null_pointer_caught
        << ",\"stack_overflow_depth\":" << c.stack_overflow_depth
        << ",\"reference_overflow_depth\":" << c.reference_overflow_depth
        << ",\"keyless_refused\":" << c.keyless_refused << ",\"compiled_odex_opened\":" << c.compiled_odex_opened
        << ",\"checksum_code_bytes\":" << c.checksum_code_bytes << ",\"suspend_rounds\":" << c.suspend_rounds
        << ",\"protected_bytes\":" << c.protected_bytes << ",\"reserved_bytes\":" << c.reserved_bytes
        << ",\"overflow_headroom_bytes\":" << c.overflow_headroom_bytes
        << ",\"stack_threads\":" << c.stack_threads << ",\"stack_committed_bytes\":" << c.stack_committed_bytes
        << ",\"stack_guard_bytes\":" << c.stack_guard_bytes
        << ",\"failure_line\":" << c.failure_line << "}\n";
    return passed ? 0 : 1;
#endif
}

// run-app (A3 product run, art/framework/ACTIVITY-HOST.md "Product run"): runs
// a user's APK interactively in its own persistent AppContainer profile over
// its own data directory DATA_ROOT/APP_ID/first, which survives the app's
// exit, later runs and Windows restarts. The runtime is staged read-only for
// the run and removed after it; the data directory and the profile stay.
// The APKs of one run-app install (art/framework/SPLIT-APK.md): the source
// file and the name it gets in /data/app/<id>/. An APK file is base.apk;
// a folder gives every *.apk in it under its own name (as a phone stores an
// app installed from Google Play: base.apk, split_config.x86_64.apk, ...),
// and each --split file its own name. Names are plain (letters, digits,
// '.', '_', '-'), unique and end in ".apk", as the original parser lists
// them; which APK is the base and whether the set belongs together is
// decided in the app process by the original PackageManager code.
#if !defined(ANDRODOS_ARM64)
static std::vector<std::pair<fs::path, std::wstring>> app_apks(const std::wstring& apk_input, const std::vector<std::wstring>& splits) {
    std::vector<std::pair<fs::path, std::wstring>> apks;
    const auto apk = fs::absolute(apk_input);
    if (fs::is_directory(apk)) {
        if (!splits.empty()) throw ElfError("Give split APKs in the folder or with --split, not both");
        for (const auto& entry : fs::directory_iterator(apk)) {
            const auto name = entry.path().filename().wstring();
            if (name.size() > 4 && name.compare(name.size() - 4, 4, L".apk") == 0 && !entry.is_directory())
                apks.emplace_back(entry.path(), name);
        }
        if (apks.empty()) throw ElfError("The folder holds no APK");
    } else {
        apks.emplace_back(apk, L"base.apk");
        for (const auto& split : splits) apks.emplace_back(fs::absolute(split), fs::path(split).filename().wstring());
    }
    if (apks.size() > 64) throw ElfError("Too many split APKs (at most 63)");
    std::set<std::wstring> seen;
    for (const auto& item : apks) {
        const auto& name = item.second;
        const bool plain = name.size() > 4 && name.size() <= 120 && name.front() != L'.' && name.compare(name.size() - 4, 4, L".apk") == 0 &&
            std::all_of(name.begin(), name.end(), [](wchar_t c) {
                return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'.' || c == L'_' || c == L'-'; });
        if (!plain) throw ElfError("Unusable APK file name: " + narrow(name));
        std::wstring folded(name);
        std::transform(folded.begin(), folded.end(), folded.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        if (!seen.insert(folded).second) throw ElfError("Two APKs named " + narrow(name));
    }
    std::sort(apks.begin(), apks.end(), [](const auto& a, const auto& b) {
        return (a.second == L"base.apk") != (b.second == L"base.apk") ? a.second == L"base.apk" : a.second < b.second; });
    return apks;
}
#endif

#if !defined(ANDRODOS_ARM64)
// The library's own copy of an installed APK is the one the app reads, as a
// phone keeps one (/data/app/<id>/base.apk): the file the manager stores at
// ROOT\apks\<sha256>.apk, with the apps' data in ROOT\data, gets a second name
// (a hard link) in the app's /data/app, and the app may read it. Only for that
// folder: the permissions belong to the file, so an APK from anywhere else is
// copied and stays as it is. False: nothing was placed (the volume has no hard
// links, the file is elsewhere), and the caller copies.
static bool place_library_apk(const fs::path& from, const fs::path& placed, const fs::path& data_root, const std::wstring& user, const std::wstring& sid) {
    const auto name = from.filename().wstring();
    if (name.size() != 68 || name.compare(64, 4, L".apk") != 0 ||
        !std::all_of(name.begin(), name.begin() + 64, [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'); })) return false;
    std::error_code error;
    const auto library = fs::absolute(data_root).parent_path() / L"apks";
    if (!fs::equivalent(from.parent_path(), library, error) || error) return false;
    {
        Handle file(CreateFileW(from.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if (!file || !GetFileInformationByHandle(file.get(), &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) return false;
        const auto size = static_cast<uint64_t>(info.nFileSizeHigh) << 32 | info.nFileSizeLow;
        if (size < 64 || size > 512ull * 1024 * 1024) return false;  // the copy says what is wrong
    }
    if (!CreateHardLinkW(placed.c_str(), from.c_str(), nullptr)) return false;
    try { set_acl(placed, user, {sid}, false, false); }
    catch (const std::exception&) { fs::remove(placed, error); return false; }
    return true;
}
#endif

bool valid_window_mode(const std::wstring& mode) {
    return mode == L"auto" || mode == L"phone" || mode == L"tablet" || mode == L"regular" || mode == L"fullscreen";
}

#if !defined(ANDRODOS_ARM64)
// The window placement of an app (art/framework/WINDOW-HOST.md "Window
// modes"): DATA_ROOT/APP_ID/window-placement.txt, written by the engine
// outside the app's AppContainer (the app can read but not write the app
// folder), one line:
//   androdos-window-placement 1 mode=MODE x=X y=Y width=W height=H dpi=DPI
// the outer position and client size (physical pixels at DPI) the user last
// gave the app's window in MODE. Deleting the file (the manager's "reset")
// returns the app to its mode's size.
static WindowPlacement read_placement(const fs::path& file, const std::wstring& mode) {
    std::ifstream in(file);
    std::string text, saved_mode;
    const std::string header = "androdos-window-placement 1 ";
    WindowPlacement placement;
    if (!in || !std::getline(in, text) || text.size() > 512 || text.compare(0, header.size(), header) != 0 ||
        !placement_fields(text, header.size(), placement, &saved_mode)) return {};
    if (widen(saved_mode) != mode) return {};  // placed in another mode: the chosen mode's size
    return placement;
}
static void write_placement(const fs::path& file, const std::wstring& mode, const WindowPlacement& placement) {
    const fs::path temporary(file.wstring() + L".tmp");
    {
        std::ofstream out(temporary, std::ios::trunc);
        out << "androdos-window-placement 1 mode=" << narrow(mode) << " x=" << placement.x << " y=" << placement.y
            << " width=" << placement.width << " height=" << placement.height << " dpi=" << placement.dpi << "\n";
        if (!out) return;
    }
    if (!MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) { std::error_code e; fs::remove(temporary, e); }
}
#endif

#if !defined(ANDRODOS_ARM64)
// One run of an app at a time. An app closed a moment ago is still ending (its
// process, then the removal of its runtime copy): the next run waits for that
// instead of failing on files in use. Only this user's session sees the name,
// and an AppContainer has a namespace of its own, so no app can hold it.
class AppRun {
public:
    // An app that is running shows its window instead: OpenedRunningApp.
    // `hidden`: nobody asked for its window, and one that is ending is waited for.
    explicit AppRun(const fs::path& root, bool open_running, bool hidden = false) {
        std::wstring key = root.wstring();
        for (auto& c : key) c = static_cast<wchar_t>(towlower(c));
        uint64_t hash = 14695981039346656037ull;
        for (const wchar_t c : key) hash = (hash ^ static_cast<uint64_t>(c)) * 1099511628211ull;
        mutex_ = CreateMutexW(nullptr, FALSE, (L"Local\\AndroDos.AppRun." + std::to_wstring(hash)).c_str());
        if (!mutex_) throw std::runtime_error("Create the app's run lock");
        DWORD first = WaitForSingleObject(mutex_, 0);
        if (first == WAIT_TIMEOUT && open_running && !hidden && end_stuck_app(root)) {
            // It never came to a window, and its user opens it again: from the start.
            std::cerr << "ANDRODOS_APP_RUN=ended the previous run, which was stuck\n";
        }
        DWORD wait = first;
        bool told = false;
        // An app that is starting can be opened once its code runs; one that is ending gives up its events.
        for (const auto until = GetTickCount64() + 30000; wait == WAIT_TIMEOUT && GetTickCount64() < until;) {
            if (open_running && running_app(root)) {
                if (hidden) {
                    CloseHandle(mutex_);
                    throw AlreadyRuns{};
                }
                // One that was just ending did not hear it: within these two seconds it gives up
                // its events or ends, and this run goes on.
                bool runs = open_running_app(root);
                for (int i = 0; i < 20 && runs && wait == WAIT_TIMEOUT; ++i) {
                    wait = WaitForSingleObject(mutex_, 100);
                    runs = running_app(root);
                }
                if (wait == WAIT_TIMEOUT && runs) {
                    CloseHandle(mutex_);
                    std::cerr << "ANDRODOS_APP_RUN=opened the running app\n";
                    throw OpenedRunningApp{};
                }
                if (wait != WAIT_TIMEOUT) break;
            }
            if (!told) std::cerr << "ANDRODOS_APP_RUN=waiting for the previous run\n";
            told = true;
            wait = WaitForSingleObject(mutex_, 200);
        }
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
            CloseHandle(mutex_);
            throw std::runtime_error("The app is still running");
        }
    }
    ~AppRun() { ReleaseMutex(mutex_); CloseHandle(mutex_); }
    AppRun(const AppRun&) = delete;
    AppRun& operator=(const AppRun&) = delete;
private:
    HANDLE mutex_ = nullptr;
};
// Removes a copy of the last run; a file another program is reading (a virus
// scanner) is tried again for ten seconds.
static bool remove_copy(const fs::path& folder) {
    std::error_code error;
    for (int attempt = 0; attempt < 50; ++attempt) {
        fs::remove_all(folder, error);
        if (!error) return true;
        Sleep(200);
    }
    return false;
}
#endif

#if !defined(ANDRODOS_ARM64)
// The processes of system apps (art/framework/SYSTEM-APPS.md "Processes of
// their own"), all in DATA_ROOT\.system, a name no app id can have.
constexpr uint32_t kFirstSystemUid = 10500, kFirstAppUid = 10600, kLastAppUid = 19999;
static std::wstring system_sid(const std::string& system_user) {
    PSID sid = nullptr;
    const auto status = DeriveAppContainerSidFromAppContainerName((L"AndroDos.System." + widen(system_user)).c_str(), &sid);
    if (FAILED(status)) throw std::runtime_error("System app profile failed: " + std::to_string(static_cast<unsigned long>(status)));
    const auto text = sid_text(sid);
    FreeSid(sid);
    return text;
}
static std::wstring hub_name(const fs::path& data_root) {
    // One hub for the apps of one folder.
    std::wstring key = data_root.wstring() + L"|" + user_sid();
    for (auto& c : key) c = static_cast<wchar_t>(towlower(c));
    uint64_t hash = 14695981039346656037ull;
    for (const wchar_t c : key) hash = (hash ^ static_cast<uint64_t>(c)) * 1099511628211ull;
    return L"\\\\.\\pipe\\AndroDos.Hub." + std::to_wstring(hash);
}
// Starts this engine again, without a window. `log`: its output, or an earlier process's job and streams.
static Handle start_engine(const std::vector<std::wstring>& arguments, const fs::path& log, HANDLE job) {
    std::wstring command = quote(executable_path());
    for (const auto& argument : arguments) command += L" " + quote(argument);
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    // An earlier process of the same system user may still be ending, with its log open. The hub's own log
    // is its alone while it runs (run_profiled's start_hub).
    const DWORD share = FILE_SHARE_READ | (job ? FILE_SHARE_WRITE | FILE_SHARE_DELETE : 0u);
    Handle output(CreateFileW(log.c_str(), GENERIC_WRITE, share, &inheritable, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    require(static_cast<bool>(output), "Open the log of a system process");
    Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, OPEN_EXISTING, 0, nullptr));
    require(static_cast<bool>(input), "Open the null device");
    // Only these two handles: the caller's own streams (the manager's pipes) must not be kept open.
    HANDLE inherited[] = {output.get(), input.get()};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<uint8_t> storage(size);
    STARTUPINFOEXW startup{}; startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    require(InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size) != FALSE, "Initialize process attributes");
    struct Cleanup { LPPROC_THREAD_ATTRIBUTE_LIST value; ~Cleanup() { DeleteProcThreadAttributeList(value); } } cleanup{startup.lpAttributeList};
    require(UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr) != FALSE,
        "Set explicit handle list");
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.get(); startup.StartupInfo.hStdOutput = output.get(); startup.StartupInfo.hStdError = output.get();
    const DWORD flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED;
    PROCESS_INFORMATION info{};
    // The hub outlives the app that starts it, also when that one runs in a job that allows it.
    BOOL created = job ? FALSE : CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, flags | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr,
        &startup.StartupInfo, &info);
    if (!created) created = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &startup.StartupInfo, &info);
    require(created != FALSE, "Start a system process");
    Handle process(info.hProcess), thread(info.hThread);
    if (job && !AssignProcessToJobObject(job, process.get())) { TerminateProcess(process.get(), 1); throw std::runtime_error("Assign a system process"); }
    ResumeThread(thread.get());
    return process;
}
// The folders of a system user's process: its own, except that it only reads what the engine puts at /data/app.
// Where a system package keeps the code it unpacks for others: Google Play Services' modules. On a phone every app may
// read them there, as their owner made them so; here every AndroDos app can, and only this folder of the package's data
// (guest_system_mount.hpp puts it at its Android name).
static constexpr const wchar_t* kModules = L"app_chimera";
static void prepare_system_user(const fs::path& data_root, const std::wstring& user, const std::string& system_user, const std::vector<std::string>& packages) {
    const auto sid = system_sid(system_user);
    const auto folder = system_folder(data_root), root = folder / widen(system_user), data = root / L"first", apps = data / L"app";
    fs::create_directories(folder);
    set_acl(folder, user, {}, false, true);
    fs::create_directories(root);
    set_acl(root, user, {sid}, false, true);
    if (!fs::is_directory(data)) { fs::create_directory(data); set_acl(data, user, {sid}, true, true); }
    if (!fs::is_directory(apps)) fs::create_directory(apps);
    set_acl(apps, user, {sid}, false, true);
    for (const auto& package : packages) {
        // The package's process writes here: no link of its making is followed.
        auto modules = data;
        for (const auto& part : {std::wstring(L"user"), std::wstring(L"0"), widen(package), std::wstring(kModules)}) {
            modules /= part;
            const auto attributes = GetFileAttributesW(modules.c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) throw ElfError("A link in a system package's data");
        }
        fs::create_directories(modules);
        set_published_acl(modules, user, sid);
    }
}
static bool same_content(const fs::path& a, const fs::path& b) {
    std::error_code error;
    if (!fs::is_regular_file(b, error) || fs::is_symlink(b) || fs::file_size(a) != fs::file_size(b)) return false;
    std::ifstream one(a, std::ios::binary), two(b, std::ios::binary);
    std::vector<char> first(1u << 20), second(1u << 20);
    while (one && two) {
        one.read(first.data(), static_cast<std::streamsize>(first.size()));
        two.read(second.data(), static_cast<std::streamsize>(second.size()));
        if (one.gcount() != two.gcount() || !std::equal(first.begin(), first.begin() + one.gcount(), second.begin())) return false;
    }
    return one.eof() && two.eof();
}
// The number of an app's folder "<id>-<number>"; 0: another's folder.
static uint32_t copy_number(const std::string& folder, const std::string& id) {
    uint64_t value = 0;
    if (folder.size() <= id.size() + 1 || folder.size() > id.size() + 10 || folder.compare(0, id.size() + 1, id + "-") != 0) return 0;
    for (size_t i = id.size() + 1; i < folder.size(); ++i) {
        if (folder[i] < '0' || folder[i] > '9') return 0;
        value = value * 10 + static_cast<uint64_t>(folder[i] - '0');
    }
    return static_cast<uint32_t>(value);
}
// Where system users' processes read who an app is: copies of its APKs,
// read-only, in a folder of each. A process that has read them keeps them
// mapped, and Windows does not let a mapped file go: so they are never the
// app's own files, whose next run replaces them, and other APKs of the same app
// go to a folder with the next number. What is left behind goes when a hub starts.
class AppCopies {
public:
    AppCopies(std::vector<std::pair<fs::path, std::wstring>> places, std::wstring user) : places_(std::move(places)), user_(std::move(user)) {}
    // The folder every system user has, the newest; "" without one.
    std::string find(const std::string& id) const {
        uint32_t newest = 0;
        for (const auto& entry : fs::directory_iterator(places_.front().first)) {
            const auto name = entry.path().filename();
            if (std::all_of(places_.begin(), places_.end(), [&](const auto& place) { return fs::is_directory(place.first / name); }))
                newest = std::max(newest, copy_number(narrow(name.wstring()), id));
        }
        return newest ? id + "-" + std::to_string(newest) : std::string();
    }
    // The folder with exactly the APKs of `from`, made when there is none.
    std::string place(const std::string& id, const fs::path& from) const {
        std::vector<fs::path> apks;
        for (const auto& entry : fs::directory_iterator(from))
            if (entry.is_regular_file() && !entry.is_symlink()) apks.push_back(entry.path());
        if (apks.empty()) throw std::runtime_error("the app has no APK");
        const auto known = find(id);
        if (!known.empty() && same(widen(known), apks)) return known;
        uint32_t last = 0;
        for (const auto& place : places_)
            for (const auto& entry : fs::directory_iterator(place.first)) last = std::max(last, copy_number(narrow(entry.path().filename().wstring()), id));
        if (last >= 999999999) throw std::runtime_error("the app's APKs changed too often");
        const auto name = id + "-" + std::to_string(last + 1);
        std::vector<std::wstring> readers;
        for (const auto& place : places_) readers.push_back(place.second);
        for (const auto& place : places_) {
            const auto to = place.first / widen(name);
            fs::create_directory(to);
            set_acl(to, user_, {place.second}, false, true);
            for (const auto& apk : apks) {
                const auto target = to / apk.filename(), first = places_.front().first / widen(name) / apk.filename();
                // One copy for all system users where the volume has hard links.
                if (&place != &places_.front() && CreateHardLinkW(target.c_str(), first.c_str(), nullptr)) continue;
                stage_palette_component(apk, target, "app APK", 512 * 1024 * 1024);
                set_acl(target, user_, readers, false, false);
            }
        }
        return name;
    }
    // Before any system process runs: only `folders` stay.
    void keep(const std::vector<std::string>& folders) const {
        for (const auto& place : places_)
            for (const auto& entry : fs::directory_iterator(place.first))
                if (std::none_of(folders.begin(), folders.end(), [&](const auto& name) { return entry.path().filename() == widen(name); }))
                    (void)remove_copy(entry.path());
    }

private:
    bool same(const std::wstring& name, const std::vector<fs::path>& apks) const {
        for (const auto& place : places_) {
            const auto folder = place.first / name;
            if (static_cast<size_t>(std::distance(fs::directory_iterator(folder), fs::directory_iterator())) != apks.size()) return false;
            for (const auto& apk : apks) if (!same_content(apk, folder / apk.filename())) return false;
        }
        return true;
    }
    std::vector<std::pair<fs::path, std::wstring>> places_;  // each system user's /data/app, and its SID
    std::wstring user_;
};
// The UID each app keeps: DATA_ROOT\.system\uids.txt, "<uid> <app id>" lines.
// An app that is removed keeps its number, so no other gets what it had.
class AppUids {
public:
    explicit AppUids(fs::path file) : file_(std::move(file)) {
        std::ifstream in(file_);
        std::string line;
        while (std::getline(in, line)) {
            const auto parts = split_text(line, ' ');
            const auto uid = parts.size() == 2 && parts[0].size() == 5 ? static_cast<uint32_t>(std::strtoul(parts[0].c_str(), nullptr, 10)) : 0;
            if (uid >= kFirstAppUid && uid <= kLastAppUid && package_name(parts[1], 50)) uids_[parts[1]] = uid;
        }
    }
    const std::map<std::string, uint32_t>& all() const { return uids_; }
    uint32_t of(const std::string& id) {
        // Windows takes two ids that differ by case for one folder, so one app.
        for (const auto& [known, uid] : uids_) if (lower(known) == lower(id)) return known == id ? uid : 0;
        uint32_t next = kFirstAppUid;
        for (const auto& entry : uids_) next = std::max(next, entry.second + 1);
        if (next > kLastAppUid) return 0;
        uids_[id] = next;
        const fs::path temporary(file_.wstring() + L".tmp");
        {
            std::ofstream out(temporary, std::ios::trunc);
            for (const auto& [known, uid] : uids_) out << uid << " " << known << "\n";
            if (!out.flush()) { uids_.erase(id); return 0; }
        }
        if (!MoveFileExW(temporary.c_str(), file_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { uids_.erase(id); return 0; }
        return next;
    }
private:
    const fs::path file_;
    std::map<std::string, uint32_t> uids_;
};
// Starts an app that does not run, without a window, because a message was
// pushed to it (SYSTEM-APPS.md "Apps that wake others"). How: the manager's
// command in DATA_ROOT\.system\launcher.txt, which no app can write: the line
// "androdos-launcher 1", the program, then its arguments, one in a line; the
// app's id is added as the last. One app at a time, and an app that twice in a
// row did not come is left alone until its user opens it.
class AppWaker {
public:
    explicit AppWaker(fs::path folder) : folder_(std::move(folder)) {}
    // The app's process connected.
    void runs(const std::string& id) {
        std::lock_guard<std::mutex> hold(lock_);
        failures_.erase(id);
        ++came_[id];
        changed_.notify_all();
    }
    // "started" once it runs, or why not. Waits for it.
    std::string wake(const std::string& id, const fs::path& home) {
        std::lock_guard<std::mutex> one(turn_);
        if (running_app(home)) return "runs";
        unsigned before;
        {
            std::lock_guard<std::mutex> hold(lock_);
            const auto failed = failures_.find(id);
            if (failed != failures_.end() && failed->second >= kFailures) return "given up";
            before = came_[id];
        }
        Handle process;
        std::string why = "failed";
        try { process = launch(id); } catch (const std::exception& error) { why = std::string("failed ") + error.what(); }
        if (process) {
            const auto until = GetTickCount64() + kWakeMs;
            std::unique_lock<std::mutex> hold(lock_);
            while (came_[id] == before && GetTickCount64() < until && WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT)
                changed_.wait_for(hold, std::chrono::milliseconds(200));
            if (came_[id] != before) return "started";
        }
        std::lock_guard<std::mutex> hold(lock_);
        ++failures_[id];
        return why;
    }

private:
    static constexpr unsigned kFailures = 2;
    static constexpr ULONGLONG kWakeMs = 90000;
    Handle launch(const std::string& id) const {
        std::ifstream in(folder_ / L"launcher.txt", std::ios::binary);
        std::vector<std::string> lines;
        for (std::string line; lines.size() < 32 && std::getline(in, line);) lines.push_back(line);
        if (lines.size() < 2 || lines[0] != "androdos-launcher 1") throw std::runtime_error("no launcher");
        const fs::path program(widen(lines[1]));
        if (!program.is_absolute() || !fs::is_regular_file(program)) throw std::runtime_error("the launcher is gone");
        std::wstring command = quote(program);
        for (size_t i = 2; i < lines.size(); ++i) command += L" " + quote(widen(lines[i]));
        command += L" " + quote(widen(id));
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info{};
        // No handle of the hub's goes to it.
        BOOL created = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &startup, &info);
        if (!created) created = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info);
        if (!created) throw std::runtime_error("start error " + std::to_string(GetLastError()));
        CloseHandle(info.hThread);
        return Handle(info.hProcess);
    }
    const fs::path folder_;
    std::mutex turn_, lock_;
    std::condition_variable changed_;
    std::map<std::string, unsigned> failures_, came_;
};
#endif

int system_host(const std::wstring& runtime, const std::wstring& framework, const std::string& framework_sha256,
                const std::wstring& data_root_input, const std::wstring& system_apps, const std::string& system_apps_sha256) {
#if defined(ANDRODOS_ARM64)
    (void)runtime; (void)framework; (void)framework_sha256; (void)data_root_input; (void)system_apps; (void)system_apps_sha256;
    throw ElfError("The product run requires Windows x64");
#else
    const auto data_root = fs::absolute(data_root_input);
    const auto manifest = read_system_manifest(fs::absolute(system_apps), system_apps_sha256);
    if (manifest.users.empty()) throw ElfError("These system apps have no processes of their own");
    const auto user = user_sid();
    const auto folder = system_folder(data_root);
    SystemHost::Host host;
    host.version = system_apps_sha256;
    for (size_t i = 0; i < manifest.users.size(); ++i) {
        std::vector<std::string> packages;
        for (const auto& package : manifest.packages) if (package.user == i + 1) packages.push_back(package.name);
        prepare_system_user(data_root, user, manifest.users[i].name, packages);
        host.users.push_back({manifest.users[i].name, kFirstSystemUid + static_cast<uint32_t>(i), manifest.users[i].persistent});
    }
    static std::mutex uids_lock;
    static AppUids uids(folder / L"uids.txt");
    // The apps that are here; what system processes still have of another is removed.
    std::vector<std::pair<fs::path, std::wstring>> places;
    for (const auto& system : manifest.users) places.emplace_back(folder / widen(system.name) / L"first" / L"app", system_sid(system.name));
    const AppCopies copies(std::move(places), user);
    std::vector<std::string> kept;
    for (const auto& [id, uid] : uids.all()) {
        const auto name = fs::is_directory(data_root / widen(id)) ? copies.find(id) : std::string();
        if (name.empty()) continue;
        host.packages.push_back({uid, id, name});
        kept.push_back(name);
    }
    copies.keep(kept);
    // The system processes end with the hub, whatever ends it.
    static Handle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    require(job && SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)), "Create the system processes' job");
    host.start = [=](uint32_t number, uint32_t process) -> HANDLE {
        try {
            const auto log = folder / widen(manifest.users[number - 1].name) / L"process.log";
            std::error_code ignored;
            fs::rename(log, fs::path(log.wstring() + L".old"), ignored);
            auto started = start_engine({L"system-app", runtime, framework, widen(framework_sha256), data_root.wstring(), system_apps,
                widen(system_apps_sha256), std::to_wstring(number), std::to_wstring(process)}, log, job.get());
            HANDLE raw = nullptr;
            DuplicateHandle(GetCurrentProcess(), started.get(), GetCurrentProcess(), &raw, 0, FALSE, DUPLICATE_SAME_ACCESS);
            return raw;
        } catch (const std::exception& error) { std::cerr << "ANDRODOS_HUB start failed " << error.what() << std::endl; return nullptr; }
    };
    host.stays = manifest.stays;
    // The manager ends a hub that stays, once no app runs: before an update, and when the user turns it off.
    static Handle stop(CreateEventW(nullptr, TRUE, FALSE, app_event_name(folder, u"close").c_str()));
    if (stop) ResetEvent(stop.get());
    host.stop = stop.get();
    static AppWaker waker(folder);
    host.install = [=](const std::string& id) -> SystemHost::Package {
        waker.runs(id);
        std::lock_guard<std::mutex> hold(uids_lock);
        if (!package_name(id, 50)) return {};
        try {
            const auto uid = uids.of(id);
            const auto apks = data_root / widen(id) / L"first" / L"app" / widen(id);
            if (!uid || !fs::is_directory(apks)) return {};
            return {uid, id, copies.place(id, apks)};
        } catch (const std::exception& error) { std::cerr << "ANDRODOS_HUB install failed " << error.what() << std::endl; return {}; }
    };
    host.answer = [=](const std::string& question) -> std::string {
        const auto parts = split_text(question, ' ');
        // "wake <uid>": a message was pushed to an app that does not run.
        if (parts.size() == 2 && parts[0] == "wake") {
            std::string app;
            {
                std::lock_guard<std::mutex> hold(uids_lock);
                for (const auto& [id, uid] : uids.all()) if (std::to_string(uid) == parts[1]) app = id;
            }
            if (!manifest.stays || app.empty() || !fs::is_directory(data_root / widen(app))) return "no";
            const auto answer = waker.wake(app, data_root / widen(app));
            std::cerr << "ANDRODOS_HUB wake uid=" << parts[1] << " " << answer << std::endl;
            return answer;
        }
        // "device <uid> <device>": what the Windows user decided for an app.
        Device device{};
        if (parts.size() != 3 || parts[0] != "device" || !device_from_name(parts[2], device)) return "";
        std::lock_guard<std::mutex> hold(uids_lock);
        for (const auto& [id, uid] : uids.all()) {
            if (std::to_string(uid) != parts[1]) continue;
            const auto decision = device_decision(data_root / widen(id), device);
            return decision == DeviceDecision::Allowed ? "allowed" : decision == DeviceDecision::Denied ? "denied" : "unasked";
        }
        return "";
    };
    // This Windows user's processes only; an AppContainer needs its own SID here, and has none.
    const std::wstring sddl = L"D:P(A;;GA;;;" + user + L")S:(ML;;NRNWNX;;;ME)";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    require(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr) != FALSE, "Build the hub's ACL");
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    auto* hub = new SystemHost(std::move(host));  // its threads use it until the process ends
    const bool served = hub->run(hub_name(data_root), &security);
    if (!served) std::cerr << "ANDRODOS_HUB another one runs\n";
    std::cerr.flush(); std::cout.flush();
    TerminateProcess(GetCurrentProcess(), served ? 0 : 3);
    return 3;
#endif
}

#if !defined(ANDRODOS_ARM64)
// Starts the hub of this Windows user's system apps; it ends by itself when another one has the pipe.
static void launch_hub(const fs::path& runtime, const std::wstring& framework, const std::string& framework_sha256, const fs::path& data_root,
                       const std::wstring& system_apps, const std::string& system_apps_sha256) {
    fs::create_directories(system_folder(data_root));
    const auto log = system_folder(data_root) / L"hub.log";
    std::error_code ignored;
    fs::rename(log, fs::path(log.wstring() + L".old"), ignored);
    if (ignored && fs::exists(log)) return;  // another app's start is on its way, or the hub runs
    (void)start_engine({L"system-host", runtime.wstring(), fs::absolute(framework).wstring(), widen(framework_sha256), data_root.wstring(),
        fs::absolute(system_apps).wstring(), widen(system_apps_sha256)}, log, nullptr);
}
#endif

// system-start: the manager starts the system apps that stay (SYSTEM-APPS.md "Apps that wake others") without an app.
int system_start(const std::wstring& runtime, const std::wstring& framework, const std::string& framework_sha256,
                 const std::wstring& data_root, const std::wstring& system_apps, const std::string& system_apps_sha256) {
#if defined(ANDRODOS_ARM64)
    (void)runtime; (void)framework; (void)framework_sha256; (void)data_root; (void)system_apps; (void)system_apps_sha256;
    throw ElfError("The product run requires Windows x64");
#else
    if (!read_system_manifest(fs::absolute(system_apps), system_apps_sha256).stays) throw ElfError("None of these system apps stays");
    launch_hub(fs::absolute(runtime), framework, framework_sha256, fs::absolute(data_root), system_apps, system_apps_sha256);
    return 0;
#endif
}

#if !defined(ANDRODOS_ARM64)
// The shared copy of the runtime (engine/SHARED-RUNTIME.md) for a run, or why there is none.
struct SharedChoice { std::unique_ptr<SharedRuntime> runtime; std::string reason; };
static SharedChoice choose_shared_runtime(const fs::path& source, const std::wstring& framework_input, const std::string& framework_sha256,
                                          const std::wstring& system_apps, const SystemManifest& manifest, const std::string& system_apps_sha256,
                                          const fs::path& data_root, const std::wstring& user) {
    // Tests only: a run's own copy, as when no shared one can be made.
    wchar_t off[2]{};
    if (GetEnvironmentVariableW(L"ANDRODOS_SHARED_RUNTIME", off, 2) == 1 && off[0] == L'0') return {nullptr, "turned off"};
    try {
        // What the copy is made of. The installed files change with an update only, and then in size or time.
        std::string text = "androdos-runtime 1\nengine " + copy_with_sha256(executable_path(), {}, 256ull << 20, nullptr) +
            "\nframework " + framework_sha256 + "\nsystem " + system_apps_sha256 + "\n";
        describe_folder(source, text);
        if (!system_apps.empty()) { text += "system apps\n"; describe_folder(fs::absolute(system_apps), text); }
        std::map<std::string, std::string> pins{{"boot/framework.jar", framework_sha256}};
        for (const auto& entry : manifest.entries) pins["system/" + entry.path] = entry.sha256;
        RuntimeCopyPlan plan;
        plan.data_root = data_root;
        plan.user = user;
        plan.key = sha256_text(text);
        plan.pinned = [pins](const std::string& file) { const auto at = pins.find(file); return at == pins.end() ? std::string() : at->second; };
        plan.make = [&](const fs::path& folder) {
            const auto& reader = runtime_capability_sid();
            std::ostringstream log;
            stage_art_runtime(source, folder, user, reader, framework_input, framework_sha256, log);
            // An app may run without a boot image that was changed; a copy for every app is not made of it.
            if (!stage_boot_image(source, folder, user, reader, framework_sha256, log) && log.str().find("ANDRODOS_BOOT_IMAGE_STAGE=rejected") != std::string::npos)
                throw std::runtime_error("the boot image was refused");
            if (!system_apps.empty()) stage_system_apps(fs::absolute(system_apps), manifest, system_apps_sha256, folder, user, reader, log);
            std::vector<std::string> lines;
            std::istringstream input(log.str());
            for (std::string line; std::getline(input, line);) lines.push_back(line);
            return lines;
        };
        return {std::make_unique<SharedRuntime>(plan), ""};
    } catch (const std::exception& error) { return {nullptr, plain_reason(error)}; }
}
// `system_user`: 0 for an app; else the user of the system apps (from 1) whose
// process this is, which the hub started as its `system_process`.
static int run_profiled(const std::wstring& runtime_input, const std::wstring& apk_input, const std::wstring& framework_input,
                        const std::string& framework_sha256, const std::wstring& data_root_input, const std::wstring& app_id_input, bool internet,
                        const std::vector<std::wstring>& splits, const std::wstring& system_apps, const std::string& system_apps_sha256,
                        const std::wstring& window_mode, uint32_t system_user, uint32_t system_process, bool start_hidden = false) {
    start_times = std::make_unique<StartTimes>();
    struct EndTimes { ~EndTimes() { start_times.reset(); } } end_times;
    const auto manifest = system_apps.empty() ? SystemManifest{} : [&] {
        if (!fs::is_directory(system_apps)) throw ElfError("The system apps folder does not exist");
        return read_system_manifest(fs::absolute(system_apps), system_apps_sha256);
    }();
    if (system_user > manifest.users.size()) throw ElfError("No such system user");
    const std::wstring app_id = system_user ? widen(manifest.users[system_user - 1].name) : app_id_input;
    // The app's data directory: its id, or the system user's first package.
    const std::wstring data_id = system_user ? widen(manifest.users[system_user - 1].main) : app_id;
    // The app id names the profile and the data directory: a package-like
    // name, never a path.
    const bool id_ok = !app_id.empty() && app_id.size() <= 50 && app_id.front() != L'.' && app_id.back() != L'.' &&
        app_id.find(L"..") == std::wstring::npos && std::all_of(app_id.begin(), app_id.end(), [](wchar_t c) {
            return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'.' || c == L'_'; });
    if (!id_ok) throw ElfError("Invalid app id");
    if (!window_mode.empty() && !valid_window_mode(window_mode)) throw ElfError("Unknown window mode");
    if (framework_sha256.size() != 64 || !std::all_of(framework_sha256.begin(), framework_sha256.end(),
            [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
        throw ElfError("Expected the SHA256 of the audited Framework");
    webview_runtime = std::async(std::launch::async, find_webview_runtime);
    const auto source = fs::absolute(runtime_input), data_root = fs::absolute(data_root_input);
    const auto apks = system_user ? std::vector<std::pair<fs::path, std::wstring>>{} : app_apks(apk_input, splits);
    fs::create_directories(data_root);
    const auto root = (system_user ? system_folder(data_root) : data_root) / app_id;
    const AppRun only(root, system_user == 0, start_hidden);
    struct StartHidden { explicit StartHidden(bool on) { start_hidden_mode = on; start_in_background(on); } ~StartHidden() { start_hidden_mode = false; } } mode(start_hidden);
    Profile profile(Profile::Persistent{}, app_id, system_user != 0);
    profile.internet = internet;
    const auto user = user_sid(), sid = sid_text(profile.sid);
    const auto runtime = root / L"runtime", data = root / L"first";
    const bool existing = fs::is_directory(data);
    fs::create_directories(root);
    set_acl(root, user, {sid}, false, true);
    if (!remove_copy(runtime)) throw std::runtime_error("Cannot replace the previous runtime copy");
    if (!existing) fs::create_directory(data);
    set_acl(data, user, {sid}, true, true);
    // Guest paths (art/framework/ACTIVITY-HOST.md "Guest paths"): the app sees
    // its data directory as /data/user/0/<id> (first/user/0/<id>) and its APK
    // as /data/app/<id>/base.apk (first/app/<id>/base.apk, read-only), never a
    // host path that names the Windows user. Data an engine before 2026-12-08
    // kept in first/app (the app's data directory then) moves there once.
    const auto app_data = data / L"user" / L"0" / data_id, installed = data / L"app";
    if (!fs::exists(app_data)) {
        fs::create_directories(app_data.parent_path());
        if (!system_user && fs::is_directory(installed) && !fs::is_symlink(installed)) {
            fs::rename(installed, app_data);
            std::cerr << "ANDRODOS_APP_DATA_MOVED=first/app to /data/user/0\n";
        } else fs::create_directory(app_data);
    }
    fs::create_directories(installed);
    set_acl(installed, user, {sid}, false, true);
    if (!system_user) {  // what is there in a system process is the hub's (AppCopies)
        if (!remove_copy(installed / app_id)) throw std::runtime_error("Cannot replace the previous APK copy");
        fs::create_directory(installed / app_id);
        set_acl(installed / app_id, user, {sid}, false, true);
    }
    start_times->stage("prepare", start_times->now());
    // The runtime: the copy all apps share, looked for and checked while the
    // app's own APKs are copied. Without one: a copy of this run's own, below.
    auto choosing = std::async(std::launch::async, [&] {
        const auto begin = start_times->now();
        auto choice = choose_shared_runtime(source, framework_input, framework_sha256, system_apps, manifest, system_apps_sha256, data_root, user);
        start_times->stage("runtime", start_times->now() - begin);
        return choice;
    });
    // The APKs at their guest paths, read-only (/data/app/<id>/base.apk, and
    // split_*.apk beside it): the library's own files under these names
    // (place_library_apk), or copies. With no base.apk, the first APK is the class
    // path's: the original PackageManager refuses such a set before any app
    // code runs.
    const auto copying = start_times->now();
    size_t linked = 0;
    for (const auto& [from, name] : apks) {
        const auto placed = installed / app_id / name;
        if (place_library_apk(from, placed, data_root, user, sid)) { ++linked; continue; }
        stage_palette_component(from, placed, from == apks.front().first ? "app APK" : "split APK", 512 * 1024 * 1024);
        set_acl(placed, user, {sid}, false, false);
    }
    start_times->stage("apks", start_times->now() - copying);
    std::cerr << "ANDRODOS_APP_APKS_SHARED=" << linked << " of " << apks.size() << "\n";
    if (apks.size() > 1) std::cerr << "ANDRODOS_APP_APKS=" << apks.size() << "\n";
    // The class path's APK: the app's first, or for a system user its main
    // package's, installed from /system (HostActivityLauncher).
    const auto class_path = [&] {
        if (!system_user) return "/data/app/" + narrow(app_id) + "/" + narrow(apks.front().second);
        const auto first_package = std::find_if(manifest.packages.begin(), manifest.packages.end(), [&](const auto& p) { return p.user == system_user; });
        const auto entry = std::find_if(manifest.entries.begin(), manifest.entries.end(), [&](const auto& e) {
            return e.path.compare(0, first_package->directory.size() + 1, first_package->directory + "/") == 0; });
        return "/system/" + entry->path;
    }();
    const auto apk_in = [&](const fs::path& folder) {
        return system_user ? folder / fs::path(widen(class_path.substr(1))) : installed / app_id / apks.front().second;
    };
    bool boot_image = false;
    const size_t system_files = manifest.entries.size();
    struct RuntimeCopy { fs::path path; ~RuntimeCopy() { std::error_code error; fs::remove_all(path, error); } } copy{runtime};
    const auto stage_own = [&] {
        const auto begin = start_times->now();
        stage_art_runtime(source, runtime, user, sid, framework_input, framework_sha256);
        boot_image = stage_boot_image(source, runtime, user, sid, framework_sha256);
        // System apps from a pinned folder (art/framework/SYSTEM-APPS.md), at /system.
        if (!system_apps.empty()) stage_system_apps(fs::absolute(system_apps), manifest, system_apps_sha256, runtime, user, sid);
        // The class path's APK beside the runtime: a hard link (no second copy),
        // or a read-only copy where the volume has no hard links.
        const auto apk = runtime / L"app.apk", placed = apk_in(runtime);
        if (!CreateHardLinkW(apk.c_str(), placed.c_str(), nullptr)) stage_palette_component(placed, apk, "app APK", 512 * 1024 * 1024);
        set_acl(apk, user, {sid}, false, false);
        start_times->kind("per-run");
        start_times->stage("own_runtime", start_times->now() - begin);
    };
    auto shared = choosing.get();
    if (shared.runtime) {
        for (const auto& line : shared.runtime->lines()) {
            boot_image |= line.compare(0, 34, "ANDRODOS_BOOT_IMAGE_STAGE=verified") == 0;
            std::cerr << line << "\n";
        }
        std::cerr << "ANDRODOS_RUNTIME_COPY shared=1 made=" << (shared.runtime->made() ? 1 : 0) << " files=" << shared.runtime->files()
            << " bytes=" << shared.runtime->bytes();
        if (!shared.runtime->refused().empty()) std::cerr << " replaced=\"" << shared.runtime->refused() << "\"";
        std::cerr << "\n";
        start_times->kind(shared.runtime->made() ? "made" : "shared");
    } else {
        std::cerr << "ANDRODOS_RUNTIME_COPY shared=0 reason=\"" << shared.reason << "\"\n";
        stage_own();
    }
    // Certificates somebody added to this PC (an internet filter's, a company's), which the app then trusts too, as browsers here do.
    if (internet) {
        const auto begin = start_times->now();
        try {
            const auto roots = stage_windows_roots(source / L"etc/security/cacerts", root / L"cacerts",
                [&](const fs::path& path, bool directory) { set_acl(path, user, {sid}, false, directory); });
            std::cerr << "ANDRODOS_WINDOWS_ROOTS added=" << roots.added << " refused=" << roots.refused << " made=" << (roots.made ? 1 : 0) << "\n";
        } catch (const std::exception& error) {  // the app has Android's own list
            std::cerr << "ANDRODOS_WINDOWS_ROOTS unavailable reason=\"" << error.what() << "\"\n";
        }
        start_times->stage("roots", start_times->now() - begin);
    }
    // An isolation control: a file of the user's next to the app's data.
    const auto host = root / L"host-canary.txt";
    { std::ofstream file(host); file << "AndroDos host canary"; }
    set_acl(host, user, {}, false, false);
    std::cerr << "ANDRODOS_APP_PROFILE=" << (profile.created ? "created" : "existing")
        << "\nANDRODOS_APP_DATA=" << (existing ? "existing" : "new") << "\n";
    struct BootImageMode { ~BootImageMode() { boot_image_mode = false; app_id_mode.clear(); modules_value.clear(); window_mode_value.clear(); hub_link.reset(); } } reset_boot_image_mode;
    app_id_mode = data_id;
    for (const auto& package : manifest.packages) {  // of the others: its own are where its data is
        if (package.user == system_user) continue;
        modules_value += (modules_value.empty() ? system_folder(data_root).wstring() + L"|" : L";") + widen(manifest.users[package.user - 1].name + "/" + package.name);
    }
    const auto connect_hub = [&] {
        if (manifest.users.empty()) return;
        const auto begin = start_times->now();
        const auto start_hub = [&] { launch_hub(source, framework_input, framework_sha256, data_root, system_apps, system_apps_sha256); };
        try {
            hub_link = std::make_unique<HubLink>(hub_name(data_root), system_apps_sha256,
                system_user ? "system " + std::to_string(system_process) : "app " + narrow(app_id), system_user ? std::function<void()>() : start_hub,
                system_user ? 20000 : 45000);
            std::cerr << "ANDRODOS_SYSTEM_HOST connected\n";
        } catch (const std::exception& error) {
            // The app runs without them, as on a phone whose services do not answer.
            if (system_user) throw;
            std::cerr << "ANDRODOS_SYSTEM_HOST unavailable reason=\"" << error.what() << "\"\n";
        }
        if (system_user) stream_limit = 16u << 20;
        start_times->stage("hub", start_times->now() - begin);
    };
    // The window mode, with the placement the user gave the window in it on
    // an earlier run; the placement the app reports this run replaces it.
    const auto placement_file = root / L"window-placement.txt";
    // Automatic keeps its placements under another name since it opens a phone
    // (beta 6): the large windows it gave before are not brought back.
    const std::wstring kept_mode = window_mode == L"auto" ? L"automatic" : window_mode;
    const auto saved = window_mode.empty() ? WindowPlacement{} : read_placement(placement_file, kept_mode);
    window_mode_value = window_mode;
    if (saved.valid)
        window_mode_value += L"," + std::to_wstring(saved.x) + L"," + std::to_wstring(saved.y) + L"," + std::to_wstring(saved.width) + L"," +
            std::to_wstring(saved.height) + L"," + std::to_wstring(saved.dpi);
    { std::lock_guard<std::mutex> hold(placement_lock); last_placement = {}; }
    const auto run = [&] {
        boot_image_mode = boot_image;
        if (!shared.runtime)
            return run_child(runtime / L"AndroDos.Engine.exe", runtime / L"app.apk", data / L"own.txt", host, host, &profile, nullptr, false, true, true);
        const auto& folder = shared.runtime->folder();
        // DATA_ROOT\.runtime\<copy>\runtime
        const SharedRun from{folder, L"../../../" + (system_user ? system_folder(data_root).filename().wstring() + L"/" : std::wstring()) + app_id + L"/first",
            widen(class_path)};
        return run_child(folder / L"AndroDos.Engine.exe", apk_in(folder), data / L"own.txt", host, host, &profile, nullptr, false, true, true, &from);
    };
    connect_hub();
    const auto report = [&] {
        try { return run(); }
        catch (const std::exception&) {
            std::cerr << start_times->print(true);
            // Once the VM ran, how it ended is the app's own doing.
            if (!shared.runtime || start_times->vm_started()) throw;
        }
        std::cerr << "ANDRODOS_RUNTIME_COPY shared=0 reason=\"the app did not start from the shared copy\"\n";
        shared.runtime.reset();
        start_times->restart();
        stage_own();
        connect_hub();
        return run();
    }();
    const bool from_shared = shared.runtime != nullptr;
    shared.runtime.reset();
    WindowPlacement reported;
    { std::lock_guard<std::mutex> hold(placement_lock); reported = last_placement; }
    if (!window_mode.empty() && reported.valid) write_placement(placement_file, kept_mode, reported);
    const auto& f = report.framework;
    const bool passed = report.appcontainer == 1 && report.sid_match == 1 && report.secret_environment_exposed == 0 &&
        report.result.host_read == -ERROR_ACCESS_DENIED && f.version == ADR_FRAMEWORK_PROBE_VERSION && f.appcontainer == 1 &&
        f.vm_created == 1 && f.lifecycle_called == 1 && (f.vm_destroyed == 1 || f.threads_left > 0 || f.process_ended == 1) && f.failure_line == 0;
    std::cout << "{\"passed\":" << (passed ? "true" : "false") << ",\"product_run\":true,\"app_id\":\"" << narrow(app_id)
        << "\",\"profile\":\"" << narrow(profile.name) << "\",\"profile_sid\":\"" << narrow(sid)
        << "\",\"profile_created\":" << (profile.created ? "true" : "false")
        << ",\"data_existing\":" << (existing ? "true" : "false") << ",\"appcontainer\":" << report.appcontainer
        << ",\"host_read\":" << report.result.host_read
        << ",\"app_ran_and_closed\":" << (f.lifecycle_called ? "true" : "false")
        << ",\"vm_destroyed\":" << (f.vm_destroyed ? "true" : "false")
        << ",\"threads_left\":" << f.threads_left
        << ",\"process_ended\":" << (f.process_ended ? "true" : "false")
        << ",\"renderer_threads\":" << f.renderer_threads
        << ",\"internet_capability\":" << (internet ? "true" : "false")
        << ",\"window_mode\":\"" << (window_mode.empty() ? std::string("none") : narrow(window_mode)) << "\""
        << ",\"window_placement_offered\":" << (saved.valid ? "true" : "false")
        << ",\"window_placement_saved\":" << (!window_mode.empty() && reported.valid ? "true" : "false")
        << ",\"apks\":" << apks.size()
        << ",\"system_app_files\":" << system_files
        << ",\"system_processes\":" << manifest.users.size()
        << ",\"webview\":" << last_webview
        << ",\"boot_image\":" << (boot_image ? "true" : "false")
        << ",\"runtime_shared\":" << (from_shared ? "true" : "false")
        << ",\"peak_memory_bytes\":" << last_usage.peak_memory << ",\"peak_working_set_bytes\":" << last_usage.peak_working_set
        << ",\"cpu_user_ms\":" << last_usage.cpu_user_ms
        << ",\"cpu_kernel_ms\":" << last_usage.cpu_kernel_ms << ",\"wall_ms\":" << last_usage.wall_ms << "}\n" << std::flush;
    SharedRuntime::clean(data_root);  // what an update left, once no run uses it
    return passed ? 0 : 1;
}
#endif

int run_app(const std::wstring& runtime, const std::wstring& apk, const std::wstring& framework, const std::string& framework_sha256,
            const std::wstring& data_root, const std::wstring& app_id, bool internet, const std::vector<std::wstring>& splits,
            const std::wstring& system_apps, const std::string& system_apps_sha256, const std::wstring& window_mode, bool start_hidden, bool block_ads,
            const std::wstring& kept_ads, const BlockedSites& sites) {
#if defined(ANDRODOS_ARM64)
    (void)runtime; (void)apk; (void)framework; (void)framework_sha256; (void)data_root; (void)app_id; (void)internet;
    (void)splits; (void)system_apps; (void)system_apps_sha256; (void)window_mode; (void)start_hidden; (void)block_ads; (void)kept_ads; (void)sites;
    throw ElfError("The product run requires Windows x64");
#else
    block_ads_mode = block_ads;
    if (block_ads) std::cerr << "ANDRODOS_ADS blocked=1\n";
    kept_ads_value = kept_ads;
    // Without its list the app would open what the user has blocked: better not at all.
    if (!sites.kinds.empty() && !fs::exists(fs::path(runtime) / L"etc/sites/sites.bin")) throw ElfError("The list of blocked sites is missing");
    blocked_sites = sites;
    if (!sites.kinds.empty() || !sites.refused.empty()) std::cerr << "ANDRODOS_SITES blocked=1\n";
    try {
        return run_profiled(runtime, apk, framework, framework_sha256, data_root, app_id, internet, splits, system_apps, system_apps_sha256, window_mode, 0, 0, start_hidden);
    } catch (const AlreadyRuns&) {
        std::cout << "{\"product_run\":true,\"app_id\":\"" << narrow(app_id) << "\",\"already_runs\":true}\n" << std::flush;
    } catch (const OpenedRunningApp&) {
        std::cout << "{\"product_run\":true,\"app_id\":\"" << narrow(app_id) << "\",\"opened_running_app\":true}\n" << std::flush;
    } catch (const ClosedUnanswered&) {
        std::cout << "{\"product_run\":true,\"app_id\":\"" << narrow(app_id) << "\",\"closed_unanswered\":true}\n" << std::flush;
    }
    return 0;
#endif
}

int system_app(const std::wstring& runtime, const std::wstring& framework, const std::string& framework_sha256, const std::wstring& data_root,
               const std::wstring& system_apps, const std::string& system_apps_sha256, unsigned system_user, unsigned process) {
#if defined(ANDRODOS_ARM64)
    (void)runtime; (void)framework; (void)framework_sha256; (void)data_root; (void)system_apps; (void)system_apps_sha256; (void)system_user; (void)process;
    throw ElfError("The product run requires Windows x64");
#else
    if (!system_user) throw ElfError("No such system user");
    return run_profiled(runtime, L"", framework, framework_sha256, data_root, L"", true, {}, system_apps, system_apps_sha256, L"phone", system_user, process);
#endif
}

int self_test(const std::wstring& fixture) {
    // Inspect untrusted bytes in the controller, but execute them only in the child container.
    const auto modules = ModuleSet::read(fixture); const auto& metadata = modules.files[0]->elf;
    bool palette_required = false, low4g_required = false, memmap_required = false, dex_required = false;
    for (const auto& module : modules.files) for (const auto& symbol : module->dynamic.symbols) {
        palette_required |= symbol.section == 0 && symbol.name == "androdos_art_palette";
        low4g_required |= symbol.section == 0 && symbol.name == "androdos_memory_map_low4g";
        memmap_required |= symbol.section == 0 && symbol.name == "androdos_art_memmap_test";
        dex_required |= symbol.section == 0 && symbol.name == "androdos_art_dex_test";
    }
#if defined(ANDRODOS_ARM64)
    constexpr uint16_t native_machine = 183;
#else
    constexpr uint16_t native_machine = 62;
#endif
    if (metadata.machine != native_machine) throw std::runtime_error("Select a guest fixture for this engine architecture");
    const auto root = fs::temp_directory_path() / (L"AndroDos engine שלום " + random_id());
    fs::create_directories(root);
    struct Workspace { fs::path root; ~Workspace() { std::error_code e; fs::remove_all(root, e); } } workspace{root};
    Profile first, second;
    const auto user = user_sid(), a = sid_text(first.sid), b = sid_text(second.sid);
    const auto runtime = root / L"runtime", data_a = root / L"first", data_b = root / L"second";
    fs::create_directories(runtime); fs::create_directories(data_a); fs::create_directories(data_b);
    set_acl(root, user, {a, b}, false, true);
    set_acl(runtime, user, {a, b}, false, true);
    set_acl(data_a, user, {a}, true, true); set_acl(data_b, user, {b}, true, true);
    const auto exe = runtime / L"AndroDos.Engine.exe", guest = runtime / L"androdos-root.so";
    fs::copy_file(executable_path(), exe);
    set_acl(exe, user, {a, b}, false, false);
    if (palette_required) {
        const auto source_directory = fs::path(executable_path()).parent_path();
        for (const auto* name : {L"AndroDos.ArtPalette.Client.dll", L"AndroDos.ArtPalette.System.dll"}) {
            const auto staged = runtime / name;
            stage_palette_component(source_directory / name, staged);
            set_acl(staged, user, {a, b}, false, false);
        }
    }
    if (dex_required) {
        const auto name = L"AndroDos.ArtDex.dll";
        const auto staged = runtime / name;
        stage_palette_component(fs::path(executable_path()).parent_path() / name, staged, "dex");
        set_acl(staged, user, {a, b}, false, false);
    }
    if (memmap_required) {
        const auto name = L"AndroDos.ArtMemMap.dll";
        const auto staged = runtime / name;
        stage_palette_component(fs::path(executable_path()).parent_path() / name, staged, "memmap");
        set_acl(staged, user, {a, b}, false, false);
    }
    for (const auto& module : modules.files) {
        const auto staged = runtime / module->name;
        { std::ofstream file(staged, std::ios::binary);
          file.write(reinterpret_cast<const char*>(module->bytes.data()), static_cast<std::streamsize>(module->bytes.size()));
          if (!file) throw std::runtime_error("Cannot stage ELF module snapshot"); }
        set_acl(staged, user, {a, b}, false, false);
    }
    const auto host = root / L"host-canary.txt", peer = data_b / L"peer-canary.txt", own = data_a / L"own.txt";
    { std::ofstream f(host); f << "AndroDos fake host canary " << narrow(random_id()); }
    { std::ofstream f(peer); f << "AndroDos fake peer canary " << narrow(random_id()); }
    set_acl(host, user, {}, false, false); set_acl(peer, user, {b}, true, false);
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle unlisted(CreateFileW(host.c_str(), GENERIC_READ, FILE_SHARE_READ, &inheritable, OPEN_EXISTING, 0, nullptr));
    require(static_cast<bool>(unlisted), "Create intentionally unlisted handle");
    SetEnvironmentVariableW(L"ANDRODOS_TEST_SECRET", L"synthetic-test-value");
    struct EnvironmentCleanup { ~EnvironmentCleanup() { SetEnvironmentVariableW(L"ANDRODOS_TEST_SECRET", nullptr); } } env_cleanup;
    const auto control = run_child(exe, guest, own, host, peer, nullptr, unlisted.get());
    const auto isolated = run_child(exe, guest, own, host, peer, &first, unlisted.get());
    const char payload[] = "androdos-private-data\n";
    constexpr auto payload_size = static_cast<int64_t>(sizeof(payload) - 1);
    uint64_t checksum = 0; for (size_t i = 0; i < sizeof(payload) - 1; ++i) checksum += static_cast<unsigned char>(payload[i]);
    const bool passed = control.appcontainer == 0 && control.result.host_read > 0 && control.result.peer_read > 0 &&
        control.unlisted_handle_exposed == 1 && control.secret_environment_exposed == 1 &&
        isolated.appcontainer == 1 && isolated.sid_match == 1 && isolated.guest_magic == ANDRODOS_PROBE_MAGIC && isolated.relocations > 0 &&
        isolated.result.version == ANDRODOS_PROBE_ABI && isolated.result.own_written == payload_size &&
        isolated.result.own_read == payload_size && isolated.result.checksum == checksum &&
        isolated.result.host_read == -ERROR_ACCESS_DENIED && isolated.result.peer_read == -ERROR_ACCESS_DENIED &&
        isolated.unlisted_handle_exposed == 0 && isolated.secret_environment_exposed == 0 && isolated.tls_cleaned == 1 &&
        (isolated.tls_modules == 0 || (isolated.tls_workers == 3 && isolated.tls_isolation == 1) ||
         (isolated.result.resource_workers == 3 && isolated.result.resource_tls == 3) ||
         (isolated.result.aosp_workers == 8 && isolated.result.aosp_tls == 8) ||
         (isolated.result.sync_workers == 10 && isolated.result.sync_tls == 10) ||
         (isolated.result.thread_workers == 10 && isolated.result.thread_tls == 10)) &&
        isolated.resources.live_maps == 0 && isolated.resources.live_bytes == 0 && isolated.resources.live_threads == 0 &&
        (!dex_required || (isolated.art_dex.version == ADR_DEX_VERSION && isolated.art_dex.passed == 1 &&
            isolated.art_dex.checks >= 140 && isolated.art_dex.positive_cases == 3 && isolated.art_dex.negative_cases == 9 &&
            isolated.art_dex.repeat_rounds == 64 && isolated.art_dex.answer_bytecode_verified == 3 &&
            isolated.art_dex.live_regions == 0 && isolated.art_dex.live_pages == 0 && isolated.art_dex.failure_line == 0 &&
            isolated.result.resource_value == 42 && isolated.result.resource_denied == 2 && isolated.result.resource_failure_line == 0)) &&
        (!memmap_required || (isolated.art_memmap.version == ADR_MEMMAP_VERSION && isolated.art_memmap.passed == 1 &&
            isolated.art_memmap.checks > 4000 && isolated.art_memmap.anonymous_maps >= 261 &&
            isolated.art_memmap.worker_rounds == 256 && isolated.art_memmap.reservation_splits == 1 &&
            isolated.art_memmap.live_regions == 0 && isolated.art_memmap.live_pages == 0 &&
            isolated.art_memmap.low_highest_end > 65536 && isolated.art_memmap.low_highest_end < UINT64_C(0x100000000) &&
            isolated.result.resource_value == 42 && isolated.result.resource_denied == 2 && isolated.result.resource_failure_line == 0)) &&
        (!low4g_required || (isolated.resources.low4g_maps_created == 200 &&
            isolated.resources.low4g_highest_end > 0x10000 && isolated.resources.low4g_highest_end < UINT64_C(0x100000000) &&
            isolated.resources.maps_created == 208 && isolated.resources.explicit_unmaps == 192 && isolated.resources.automatic_unmaps == 16 &&
            isolated.result.resource_value == 6 && isolated.result.resource_workers == 3 && isolated.result.resource_denied == 5 &&
            isolated.result.resource_limits == 2 && isolated.result.resource_failure_line == 0)) &&
        (!palette_required || (isolated.palette.version == ADR_PALETTE_VERSION && isolated.palette.priority_verified == 15 &&
            isolated.palette.thread_cleanups == 4 && isolated.palette.automatic_ends == 4 && isolated.palette.begins == 7 &&
            isolated.palette.ends == 7 && isolated.palette.nanos > 0 && isolated.palette.errors == 1 && isolated.palette.cleanup_errors == 0 &&
            isolated.result.resource_value == 1033 && isolated.result.resource_workers == 3 && isolated.result.resource_failure_line == 0));
    first.remove(); second.remove();
    unlisted.reset();
    fs::remove_all(root);
    std::cout << "{\"protocol\":7,\"milestone\":\"aosp-thread-keys\",\"android_apk_supported\":false,"
        << "\"machine\":" << metadata.machine << ",\"positive_control_host_read\":" << control.result.host_read
        << ",\"positive_control_peer_read\":" << control.result.peer_read << ",\"appcontainer\":" << isolated.appcontainer
        << ",\"positive_control_handle_visible\":" << control.unlisted_handle_exposed
        << ",\"positive_control_environment_visible\":" << control.secret_environment_exposed
        << ",\"sid_verified_by_parent\":true,\"relative_relocations\":" << isolated.relocations
        << ",\"loaded_modules\":" << isolated.loaded_modules << ",\"symbol_relocations\":" << isolated.symbol_relocations
        << ",\"initializers\":" << isolated.initializers << ",\"relro_pages\":" << isolated.relro_pages
        << ",\"link_value\":" << isolated.result.link_value
        << ",\"art_palette_connected\":" << (isolated.palette.version == ADR_PALETTE_VERSION ? "true" : "false")
        << ",\"palette_calls\":" << isolated.palette.calls
        << ",\"palette_priority_verified\":" << isolated.palette.priority_verified
        << ",\"palette_thread_cleanups\":" << isolated.palette.thread_cleanups
        << ",\"palette_automatic_ends\":" << isolated.palette.automatic_ends
        << ",\"palette_begins\":" << isolated.palette.begins << ",\"palette_ends\":" << isolated.palette.ends
        << ",\"palette_nanos\":" << isolated.palette.nanos << ",\"palette_errors\":" << isolated.palette.errors
        << ",\"palette_cleanup_errors\":" << isolated.palette.cleanup_errors
        << ",\"art_dex_passed\":" << isolated.art_dex.passed
        << ",\"art_dex_checks\":" << isolated.art_dex.checks
        << ",\"art_dex_positive_cases\":" << isolated.art_dex.positive_cases
        << ",\"art_dex_negative_cases\":" << isolated.art_dex.negative_cases
        << ",\"art_dex_dex_files\":" << isolated.art_dex.dex_files
        << ",\"art_dex_classes\":" << isolated.art_dex.classes
        << ",\"art_dex_methods\":" << isolated.art_dex.methods
        << ",\"art_dex_answer_bytecode_verified\":" << isolated.art_dex.answer_bytecode_verified
        << ",\"art_dex_repeat_rounds\":" << isolated.art_dex.repeat_rounds
        << ",\"art_dex_live_regions\":" << isolated.art_dex.live_regions
        << ",\"art_dex_live_pages\":" << isolated.art_dex.live_pages
        << ",\"art_dex_failure_line\":" << isolated.art_dex.failure_line
        << ",\"art_memmap_passed\":" << isolated.art_memmap.passed
        << ",\"art_memmap_checks\":" << isolated.art_memmap.checks
        << ",\"art_memmap_anonymous_maps\":" << isolated.art_memmap.anonymous_maps
        << ",\"art_memmap_worker_rounds\":" << isolated.art_memmap.worker_rounds
        << ",\"art_memmap_reservation_splits\":" << isolated.art_memmap.reservation_splits
        << ",\"art_memmap_low_highest_end\":" << isolated.art_memmap.low_highest_end
        << ",\"art_memmap_live_regions\":" << isolated.art_memmap.live_regions
        << ",\"art_memmap_live_pages\":" << isolated.art_memmap.live_pages
        << ",\"tls_modules\":" << isolated.tls_modules << ",\"tls_relocations\":" << isolated.tls_relocations
        << ",\"tls_workers\":" << isolated.tls_workers << ",\"tls_contexts\":" << isolated.tls_contexts
        << ",\"tls_isolation\":" << isolated.tls_isolation << ",\"tls_cleaned\":" << isolated.tls_cleaned
        << ",\"tls_initial\":" << isolated.result.tls_initial << ",\"tls_final\":" << isolated.result.tls_final
        << ",\"tls_zero\":" << isolated.result.tls_zero << ",\"tls_canary\":" << isolated.result.tls_canary
        << ",\"tls_worker_initial\":" << isolated.tls_worker_initial << ",\"tls_worker_final\":" << isolated.tls_worker_final
        << ",\"resource_value\":" << isolated.result.resource_value
        << ",\"resource_workers\":" << isolated.result.resource_workers
        << ",\"resource_denied\":" << isolated.result.resource_denied
        << ",\"resource_tls\":" << isolated.result.resource_tls
        << ",\"resource_errors\":" << isolated.result.resource_errors
        << ",\"resource_limits\":" << isolated.result.resource_limits
        << ",\"resource_ctor\":" << isolated.result.resource_ctor
        << ",\"resource_failure_line\":" << isolated.result.resource_failure_line
        << ",\"aosp_guard_runs\":" << isolated.result.aosp_guard_runs
        << ",\"aosp_once_runs\":" << isolated.result.aosp_once_runs
        << ",\"aosp_abort_runs\":" << isolated.result.aosp_abort_runs
        << ",\"aosp_workers\":" << isolated.result.aosp_workers
        << ",\"aosp_tls\":" << isolated.result.aosp_tls
        << ",\"aosp_bridge_rejections\":" << isolated.result.aosp_bridge_rejections
        << ",\"aosp_value\":" << isolated.result.aosp_value
        << ",\"aosp_failure_line\":" << isolated.result.aosp_failure_line
        << ",\"sync_mutex_value\":" << isolated.result.sync_mutex_value
        << ",\"sync_cond_value\":" << isolated.result.sync_cond_value
        << ",\"sync_timed_out\":" << isolated.result.sync_timed_out
        << ",\"sync_owner_checks\":" << isolated.result.sync_owner_checks
        << ",\"sync_rejections\":" << isolated.result.sync_rejections
        << ",\"sync_workers\":" << isolated.result.sync_workers
        << ",\"sync_tls\":" << isolated.result.sync_tls
        << ",\"sync_failure_line\":" << isolated.result.sync_failure_line
        << ",\"sync_timeout_min_ns\":" << isolated.result.sync_timeout_min_ns
        << ",\"sync_timeout_max_ns\":" << isolated.result.sync_timeout_max_ns
        << ",\"thread_workers\":" << isolated.result.thread_workers
        << ",\"thread_tls\":" << isolated.result.thread_tls
        << ",\"thread_value\":" << isolated.result.thread_value
        << ",\"thread_rejections\":" << isolated.result.thread_rejections
        << ",\"key_destructors\":" << isolated.result.key_destructors
        << ",\"key_rounds\":" << isolated.result.key_rounds
        << ",\"key_rejections\":" << isolated.result.key_rejections
        << ",\"key_capacity\":" << isolated.result.key_capacity
        << ",\"thread_cleanup_verified\":" << isolated.result.thread_cleanup_verified
        << ",\"thread_failure_line\":" << isolated.result.thread_failure_line
        << ",\"maps_created\":" << isolated.resources.maps_created
        << ",\"low4g_maps_created\":" << isolated.resources.low4g_maps_created
        << ",\"low4g_highest_end\":" << isolated.resources.low4g_highest_end
        << ",\"protect_calls\":" << isolated.resources.protect_calls
        << ",\"explicit_unmaps\":" << isolated.resources.explicit_unmaps
        << ",\"automatic_unmaps\":" << isolated.resources.automatic_unmaps
        << ",\"peak_bytes\":" << isolated.resources.peak_bytes
        << ",\"live_maps\":" << isolated.resources.live_maps
        << ",\"live_bytes\":" << isolated.resources.live_bytes
        << ",\"threads_created\":" << isolated.resources.threads_created
        << ",\"threads_joined\":" << isolated.resources.threads_joined
        << ",\"automatic_joins\":" << isolated.resources.automatic_joins
        << ",\"peak_threads\":" << isolated.resources.peak_threads
        << ",\"live_threads\":" << isolated.resources.live_threads
        << ",\"waits\":" << isolated.resources.waits
        << ",\"wakes\":" << isolated.resources.wakes
        << ",\"own_written\":" << isolated.result.own_written << ",\"own_read\":" << isolated.result.own_read
        << ",\"own_checksum\":" << isolated.result.checksum << ",\"host_read\":" << isolated.result.host_read
        << ",\"peer_read\":" << isolated.result.peer_read << ",\"unlisted_handle_exposed\":" << isolated.unlisted_handle_exposed
        << ",\"secret_environment_exposed\":" << isolated.secret_environment_exposed
        << ",\"profiles_removed\":true,\"workspace_removed\":true,\"passed\":" << (passed ? "true" : "false") << "}\n";
    return passed ? 0 : 1;
}
int native_activity_main(const std::wstring& fixture, const std::wstring& destination) {
    const auto modules = ModuleSet::read(fixture, true);
#if defined(ANDRODOS_ARM64)
    constexpr uint16_t machine = 183;
#else
    constexpr uint16_t machine = 62;
#endif
    if (modules.files.size() != 1 || modules.files[0]->elf.machine != machine)
        throw ElfError("NativeActivity ABI does not match this engine");
    const fs::path output = fs::absolute(destination);
    if (fs::exists(output)) throw ElfError("NativeActivity output directory must be fresh");
    const auto root = fs::temp_directory_path() / (L"AndroDos-native-" + random_id());
    fs::create_directories(root);
    struct Workspace { fs::path root; ~Workspace() { std::error_code e; fs::remove_all(root, e); } } workspace{root};
    Profile first, second;
    const auto user = user_sid(), a = sid_text(first.sid), b = sid_text(second.sid);
    const auto runtime = root / L"runtime", data = root / L"data", peer_data = root / L"peer";
    fs::create_directories(runtime); fs::create_directories(data); fs::create_directories(peer_data);
    set_acl(root, user, {a, b}, false, true); set_acl(runtime, user, {a}, false, true);
    set_acl(data, user, {a}, true, true); set_acl(peer_data, user, {b}, true, true);
    const auto exe = runtime / L"AndroDos.Engine.exe", guest = runtime / L"androdos-root.so";
    fs::copy_file(executable_path(), exe); set_acl(exe, user, {a}, false, false);
    {
        std::ofstream file(guest, std::ios::binary);
        const auto& bytes = modules.files[0]->bytes;
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!file) throw ElfError("Cannot stage NativeActivity library snapshot");
    }
    set_acl(guest, user, {a}, false, false);
    const auto host = root / L"host-canary.txt", peer = peer_data / L"peer-canary.txt";
    { std::ofstream file(host); file << "AndroDos native host canary"; }
    { std::ofstream file(peer); file << "AndroDos native peer canary"; }
    set_acl(host, user, {}, false, false); set_acl(peer, user, {b}, true, false);
    const auto report = run_child(exe, guest, data, host, peer, &first, nullptr, true);
    if (report.appcontainer != 1 || report.sid_match != 1 || report.guest_magic != native_activity_magic ||
        report.result.version != native_activity_magic || report.result.resource_value == 0 ||
        report.result.link_value < 2 || report.result.resource_errors != 0 || report.result.own_read != 256 || report.result.own_written != 192 ||
        report.result.host_read != -ERROR_ACCESS_DENIED || report.result.peer_read != -ERROR_ACCESS_DENIED ||
        report.secret_environment_exposed != 0 || report.unlisted_handle_exposed != 0 ||
        report.resources.live_maps != 0 || report.resources.live_threads != 0)
        throw ElfError("NativeActivity execution or containment evidence failed");
    for (const auto& directory : {root, data}) {
        const auto attributes = GetFileAttributesW(directory.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
            (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
            throw ElfError("Invalid isolated NativeActivity artifact directory");
    }
    const auto frame = data / L"frame.bmp";
    const auto attr = GetFileAttributesW(frame.c_str());
    if (!fs::is_regular_file(fs::symlink_status(frame)) || attr == INVALID_FILE_ATTRIBUTES ||
        (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0 || fs::file_size(frame) != 54 + 256 * 192 * 4)
        throw ElfError("Invalid isolated NativeActivity frame artifact");
    fs::create_directories(output);
    fs::copy_file(frame, output / L"frame.bmp");
    first.remove(); second.remove();
    fs::remove_all(root);
    std::cout << "{\"protocol\":1,\"native_activity\":true,\"guest_executed\":true,\"art\":false,\"jni\":false,"
        << "\"machine\":" << machine << ",\"appcontainer\":" << report.appcontainer
        << ",\"sid_match\":" << report.sid_match << ",\"frames\":" << report.result.resource_value
        << ",\"callbacks\":" << report.result.link_value << ",\"log_calls\":" << report.result.aosp_value
        << ",\"frame_checksum\":" << report.result.checksum << ",\"width\":256,\"height\":192"
        << ",\"host_read\":" << report.result.host_read << ",\"peer_read\":" << report.result.peer_read
        << ",\"relocations\":" << report.relocations << ",\"symbol_relocations\":" << report.symbol_relocations
        << ",\"api_errors\":" << report.result.resource_errors
        << ",\"profiles_removed\":true,\"workspace_removed\":true,\"passed\":true}\n";
    return 0;
}
// gpu-diagnose RUNTIME (gpu_diagnose.cpp, art/framework/GPU-HOST.md "Owner
// diagnosis"): the probe in this process (outside), then the same probe in a
// disposable AppContainer profile over a read-only copy of the engine and of
// the runtime's ANGLE (inside), where an app's GPU selection runs. One JSON
// object on stdout; nothing in it names the user, the computer or a path.
int gpu_diagnose_child(int argc, wchar_t** argv) {
    const auto sid = process_sid(GetCurrentProcess());
    if (sid.empty() || sid != option(argc, argv, L"--sid")) throw std::runtime_error("The GPU diagnosis child must run in its AppContainer");
    std::cout << gpu_diagnose_probe(fs::path(executable_path()).parent_path().wstring()) << "\n";
    std::cout.flush();
    return 0;
}
int gpu_diagnose(const std::wstring& runtime_input) {
    const auto source = fs::absolute(runtime_input);
    for (const auto* name : {L"libEGL.dll", L"libGLESv2.dll"})
        if (!fs::is_regular_file(source / name)) throw std::runtime_error("The runtime has no ANGLE (libEGL.dll and libGLESv2.dll)");
    const auto outside = gpu_diagnose_probe(source.wstring());
    Profile profile;
    const auto user = user_sid(), sid = sid_text(profile.sid);
    const auto root = fs::temp_directory_path() / (L"AndroDos gpu diagnose " + random_id());
    fs::create_directories(root);
    struct Workspace { fs::path root; ~Workspace() { std::error_code e; fs::remove_all(root, e); } } workspace{root};
    set_acl(root, user, {sid}, false, true);
    const auto exe = root / L"AndroDos.Engine.exe";
    fs::copy_file(executable_path(), exe); set_acl(exe, user, {sid}, false, false);
    for (const auto* name : {L"libEGL.dll", L"libGLESv2.dll"}) {
        stage_palette_component(source / name, root / name, "ANGLE", 32 * 1024 * 1024);
        set_acl(root / name, user, {sid}, false, false);
    }
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE raw_read = nullptr, raw_write = nullptr;
    require(CreatePipe(&raw_read, &raw_write, &inheritable, 65536) != FALSE, "Create diagnosis pipe");
    Handle read(raw_read), write(raw_write);
    require(SetHandleInformation(read.get(), HANDLE_FLAG_INHERIT, 0) != FALSE, "Protect diagnosis pipe");
    Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, OPEN_EXISTING, 0, nullptr));
    require(static_cast<bool>(input), "Open diagnosis stdin");
    Handle job(CreateJobObjectW(nullptr, nullptr)); require(static_cast<bool>(job), "Create diagnosis job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    limits.ProcessMemoryLimit = static_cast<SIZE_T>(1024) * 1024 * 1024;
    require(SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)) != FALSE, "Set diagnosis job limits");
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
    std::vector<uint8_t> storage(size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    require(InitializeProcThreadAttributeList(attributes, 2, 0, &size) != FALSE, "Initialize diagnosis attributes");
    struct AttributeCleanup { LPPROC_THREAD_ATTRIBUTE_LIST value; ~AttributeCleanup() { DeleteProcThreadAttributeList(value); } } cleanup{attributes};
    std::vector<HANDLE> inherited = {write.get(), input.get()};
    require(UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited.data(), inherited.size() * sizeof(HANDLE), nullptr, nullptr) != FALSE,
        "Set diagnosis handle list");
    SECURITY_CAPABILITIES capabilities{}; capabilities.AppContainerSid = profile.sid;
    require(UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities, sizeof(capabilities), nullptr, nullptr) != FALSE,
        "Set diagnosis AppContainer");
    std::wstring command = quote(exe.wstring()) + L" --internal-gpu-diagnose --sid " + quote(sid);
    auto env = environment(root, false);
    STARTUPINFOEXW startup{}; startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.get(); startup.StartupInfo.hStdOutput = write.get(); startup.StartupInfo.hStdError = write.get();
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION info{};
    require(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE,
        EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
        env.data(), root.c_str(), &startup.StartupInfo, &info) != FALSE, "Create the diagnosis AppContainer process");
    Handle process(info.hProcess), thread(info.hThread);
    write.reset(); input.reset();
    std::string inside;
    std::unique_ptr<ReportDrain<262144>> drain;
    try {
        require(AssignProcessToJobObject(job.get(), process.get()) != FALSE, "Assign diagnosis job");
        if (process_sid(process.get()) != sid) throw std::runtime_error("The diagnosis child is not in its AppContainer");
        drain = std::make_unique<ReportDrain<262144>>(read.get());
        require(ResumeThread(thread.get()) != DWORD(-1), "Resume diagnosis child");
        if (WaitForSingleObject(process.get(), 120000) != WAIT_OBJECT_0) throw std::runtime_error("The diagnosis child timed out");
        drain->finish();
        DWORD exit_code = 1;
        if (!GetExitCodeProcess(process.get(), &exit_code)) exit_code = 1;
        inside.assign(drain->bytes.data(), drain->received);
        while (!inside.empty() && (inside.back() == '\n' || inside.back() == '\r')) inside.pop_back();
        // One JSON object, or the child's exit code (its error text is not
        // copied: it is not checked for paths).
        if (exit_code != 0 || drain->overflow || inside.empty() || inside.front() != '{' || inside.back() != '}' ||
            inside.find('\n') != std::string::npos)
            inside = "{\"error\":\"child-exit-" + std::to_string(exit_code) + "\"}";
    } catch (...) {
        TerminateProcess(process.get(), 1); WaitForSingleObject(process.get(), 1000);
        if (drain) drain->finish();
        throw;
    }
    process.reset(); thread.reset(); job.reset();
    profile.remove();
    std::cout << "{\"schema\":1,\"purpose\":\"AndroDos GPU diagnosis\",\"outside\":" << outside << ",\"inside\":" << inside << "}\n";
    return 0;
}
}
