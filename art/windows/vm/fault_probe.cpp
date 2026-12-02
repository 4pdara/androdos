#include "fault_handler.h"
#include "fault_platform.h"
#include "thread_tls.h"
#include "base/membarrier.h"
#include <windows.h>
#include <pthread.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>

extern "C" unsigned long _tls_index;

namespace {
constexpr size_t page_size = 4096;
constexpr uint32_t expected_value = 0x1234abcd;
constexpr DWORD nested_exception = 0xe0414401;
std::atomic<unsigned> callback_entries{0}, handled{0}, observed{0}, failures{0};

struct FaultCase {
    void* page = nullptr;
    void* peer = nullptr;
    bool nested = false;
    HANDLE entered = nullptr;
    HANDLE release = nullptr;
};
thread_local FaultCase* current_case = nullptr;

void check(bool condition, const char* name) {
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", name);
        std::exit(1);
    }
}

__attribute__((noinline)) uint32_t ReadProtected(const volatile uint32_t* address) {
    return *address;
}

bool make_writable(void* page) {
    DWORD old_protection = 0;
    return VirtualProtect(page, page_size, PAGE_READWRITE, &old_protection) != 0;
}

bool ArtCallback(int signal, siginfo_t* info, void* context) {
    callback_entries.fetch_add(1);
    auto* test = current_case;
    if (test == nullptr || info->si_addr != test->page) return false;
    const auto* native = static_cast<const CONTEXT*>(context);
    const auto pc = art::FaultManager::GetFaultPc(info, context);
    const auto read_start = reinterpret_cast<uintptr_t>(&ReadProtected);
    if (signal != SIGSEGV || info->si_code != 0 ||
        info->windows_exception_code != EXCEPTION_ACCESS_VIOLATION || pc < read_start || pc - read_start >= 64 ||
        pc != native->Rip || art::FaultManager::GetFaultSp(context) != native->Rsp) {
        failures.fetch_or(1);
        return false;
    }
    if (art::windows::CurrentArtThread() != test) {
        failures.fetch_or(32);
        return false;
    }
    if (art::windows::InstallFaultHandler(ArtCallback) != ERROR_BUSY ||
        art::windows::RemoveFaultHandler() != ERROR_BUSY) {
        failures.fetch_or(2);
        return false;
    }
    if (test->nested) {
        // The nested AV must reach the next Windows handler without re-entering
        // ART. Its recovery permits the outer delivery to finish normally.
        if (ReadProtected(static_cast<volatile uint32_t*>(test->peer)) != expected_value) failures.fetch_or(4);
    }
    if (test->entered != nullptr) {
        if (!SetEvent(test->entered) || WaitForSingleObject(test->release, 5000) != WAIT_OBJECT_0) {
            failures.fetch_or(8);
            return false;
        }
    }
    if (!make_writable(test->page)) {
        failures.fetch_or(16);
        return false;
    }
    SetLastError(0xdead);
    handled.fetch_add(1);
    return true;
}

LONG CALLBACK TraceException(EXCEPTION_POINTERS* exception) {
    static volatile LONG count = 0;
    if (InterlockedIncrement(&count) <= 4) {
        std::fprintf(stderr, "native exception %08lx pc_offset=%llx address=%llx\n",
                     exception->ExceptionRecord->ExceptionCode,
                     static_cast<unsigned long long>(exception->ContextRecord->Rip -
                         reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))),
                     static_cast<unsigned long long>(exception->ExceptionRecord->ExceptionInformation[1]));
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

LONG CALLBACK Observer(EXCEPTION_POINTERS* exception) {
    const auto* record = exception->ExceptionRecord;
    if (record->ExceptionCode == nested_exception) {
        observed.fetch_add(1);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    auto* test = current_case;
    if (test == nullptr || record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record->NumberParameters < 2) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    auto* address = reinterpret_cast<void*>(record->ExceptionInformation[1]);
    if ((address == test->page || address == test->peer) && address != nullptr && make_writable(address)) {
        observed.fetch_add(1);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void* allocate_page() {
    auto* page = VirtualAlloc(nullptr, page_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    check(page != nullptr, "allocate test page");
    *static_cast<uint32_t*>(page) = expected_value;
    return page;
}

void protect(void* page) {
    DWORD old = 0;
    check(VirtualProtect(page, page_size, PAGE_NOACCESS, &old) != 0, "protect test page");
}

void read_page(void* page) {
    check(ReadProtected(static_cast<volatile uint32_t*>(page)) == expected_value, "faulting load resumed");
}

void* fault_worker(void* argument) {
    current_case = static_cast<FaultCase*>(argument);
    check(art::windows::SetCurrentArtThread(current_case) == 0, "bind worker native TLS");
    read_page(current_case->page);
    check(art::windows::SetCurrentArtThread(nullptr) == 0, "clear worker native TLS");
    current_case = nullptr;
    return nullptr;
}

DWORD WINAPI unattached_worker(void*) {
    auto* teb = NtCurrentTeb();
    SetLastError(0x1042);
    if (art::windows::CurrentArtThread() != nullptr || GetLastError() != 0x1042 || NtCurrentTeb() != teb) {
        failures.fetch_or(64);
    }
    return 0;
}

void parallel_faults() {
    FaultCase cases[8];
    pthread_t threads[8];
    HANDLE entered[8];
    HANDLE release = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    check(release != nullptr, "parallel release event");
    const auto count = handled.load();
    for (unsigned i = 0; i < 8; ++i) {
        cases[i].page = allocate_page();
        cases[i].entered = entered[i] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        cases[i].release = release;
        check(entered[i] != nullptr, "parallel callback event");
        protect(cases[i].page);
        check(pthread_create(&threads[i], nullptr, fault_worker, &cases[i]) == 0, "parallel fault thread");
    }
    check(WaitForMultipleObjects(8, entered, TRUE, 5000) == WAIT_OBJECT_0, "eight concurrent fault callbacks");
    check(SetEvent(release) != 0, "release concurrent callbacks");
    for (unsigned i = 0; i < 8; ++i) {
        check(pthread_join(threads[i], nullptr) == 0, "join concurrent callback");
        check(VirtualFree(cases[i].page, 0, MEM_RELEASE) != 0, "free concurrent page");
        CloseHandle(entered[i]);
    }
    CloseHandle(release);
    check(handled.load() == count + 8, "all concurrent AVs recovered");
}

std::atomic<bool> removal_started{false}, removal_finished{false};
void* remove_worker(void*) {
    removal_started.store(true);
    check(art::windows::RemoveFaultHandler() == 0, "remove active handler");
    removal_finished.store(true);
    return nullptr;
}

void shutdown_check(FaultCase& test) {
    test.entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    test.release = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    check(test.entered != nullptr && test.release != nullptr, "callback synchronization events");
    protect(test.page);
    pthread_t fault_thread, removal_thread;
    check(pthread_create(&fault_thread, nullptr, fault_worker, &test) == 0, "start active fault");
    check(WaitForSingleObject(test.entered, 5000) == WAIT_OBJECT_0, "fault callback entered");
    check(pthread_create(&removal_thread, nullptr, remove_worker, nullptr) == 0, "start handler removal");
    const auto deadline = GetTickCount64() + 5000;
    while (!removal_started.load()) {
        check(GetTickCount64() < deadline, "removal thread started");
        Sleep(1);
    }
    Sleep(30);
    check(!removal_finished.load(), "shutdown waits for active callback");
    check(SetEvent(test.release) != 0, "release active callback");
    check(pthread_join(fault_thread, nullptr) == 0 && pthread_join(removal_thread, nullptr) == 0,
          "join callback and shutdown");
    check(removal_finished.load(), "shutdown completed");
    CloseHandle(test.entered);
    CloseHandle(test.release);
    test.entered = test.release = nullptr;
}
}  // namespace

int main() {
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    std::fprintf(stderr, "fault probe starting\n");
    auto* trace = AddVectoredExceptionHandler(0, TraceException);
    check(trace != nullptr, "install diagnostic observer");
    check(art::windows::CurrentArtThread() == nullptr, "uninitialized native ART TLS");
    for (unsigned i = 0; i < 64; ++i) check(art::windows::InitializeThreadTls() == 0, "initialize native TLS once");
    std::fprintf(stderr, "native TLS key initialized\n");
    CONTEXT empty{};
    check(art::FaultManager::GetFaultPc(nullptr, &empty) == 0 && art::FaultManager::GetFaultSp(&empty) == 0,
          "empty native context");
    check(art::windows::InstallFaultHandler(nullptr) == ERROR_INVALID_PARAMETER, "reject null callback");
    auto* observer = AddVectoredExceptionHandler(0, Observer);
    check(observer != nullptr, "install downstream observer");
    std::fprintf(stderr, "native context and downstream observer ready\n");
    FaultCase test{allocate_page(), allocate_page()};
    auto** tls_vector = reinterpret_cast<void**>(__readgsqword(0x58));
    void* tls_block = tls_vector[_tls_index];
    MEMORY_BASIC_INFORMATION tls_memory{};
    const auto queried = VirtualQuery(tls_block, &tls_memory, sizeof(tls_memory));
    std::fprintf(stderr, "native PE TLS index=%lu vector=%p block=%p query=%llu state=%lx protection=%lx\n",
                 _tls_index, tls_vector, tls_block, static_cast<unsigned long long>(queried),
                 tls_memory.State, tls_memory.Protect);
    check(queried != 0 && tls_memory.State == MEM_COMMIT &&
          tls_memory.Protect != PAGE_NOACCESS && (tls_memory.Protect & PAGE_GUARD) == 0,
          "native PE TLS storage is accessible");
    current_case = &test;
    auto* teb = NtCurrentTeb();
    check(art::windows::SetCurrentArtThread(&test) == 0, "bind main native TLS");
    check(art::windows::CurrentArtThread() == &test && NtCurrentTeb() == teb, "native ART TLS preserves TEB");
    std::fprintf(stderr, "native TLS main thread bound\n");
    HANDLE unattached = CreateThread(nullptr, 0, unattached_worker, nullptr, 0, nullptr);
    check(unattached != nullptr && WaitForSingleObject(unattached, 5000) == WAIT_OBJECT_0, "unattached native thread lookup");
    CloseHandle(unattached);
    std::fprintf(stderr, "native TLS initialized\n");
    for (unsigned i = 0; i < 64; ++i) {
        check(art::windows::InstallFaultHandler(ArtCallback) == 0, "install ART callback");
        check(art::windows::InstallFaultHandler(ArtCallback) == ERROR_ALREADY_EXISTS, "reject duplicate registration");
        protect(test.page);
        const auto count = handled.load();
        SetLastError(0x1241);
        read_page(test.page);
        check(GetLastError() == 0x1241, "fault recovery preserves caller last-error value");
        check(handled.load() == count + 1, "native callback handled access violation");
        check(art::windows::RemoveFaultHandler() == 0, "remove ART callback");
        check(art::windows::RemoveFaultHandler() == 0, "repeat removal");
    }
    std::fprintf(stderr, "64 recovery cycles passed\n");
    check(art::windows::InstallFaultHandler(ArtCallback) == 0, "install for chaining checks");
    protect(test.peer);
    auto count = observed.load();
    read_page(test.peer);
    check(observed.load() == count + 1, "unclaimed AV reaches downstream handler");
    count = observed.load();
    RaiseException(nested_exception, 0, 0, nullptr);
    check(observed.load() == count + 1, "other exception class reaches downstream handler");
    test.nested = true;
    protect(test.page);
    protect(test.peer);
    count = callback_entries.load();
    read_page(test.page);
    check(callback_entries.load() == count + 1, "nested fault bypasses ART callback");
    test.nested = false;
    std::fprintf(stderr, "exception chaining passed\n");
    parallel_faults();
    std::fprintf(stderr, "parallel faults passed\n");
    shutdown_check(test);
    std::fprintf(stderr, "callback shutdown passed\n");
    count = callback_entries.load();
    protect(test.page);
    read_page(test.page);
    check(callback_entries.load() == count, "removed callback stays inactive");
    current_case = nullptr;
    check(art::windows::SetCurrentArtThread(nullptr) == 0 && art::windows::CurrentArtThread() == nullptr,
          "detach main native TLS");
    check(failures.load() == 0, "fault record and native context validation");
    check(VirtualFree(test.page, 0, MEM_RELEASE) != 0 && VirtualFree(test.peer, 0, MEM_RELEASE) != 0, "release pages");
    check(RemoveVectoredExceptionHandler(observer) != 0, "remove downstream observer");
    check(RemoveVectoredExceptionHandler(trace) != 0, "remove diagnostic observer");
    const int supported = art::membarrier(art::MembarrierCommand::kQuery);
    check((supported & static_cast<int>(art::MembarrierCommand::kPrivateExpedited)) != 0, "native memory barrier available");
    check(art::membarrier(art::MembarrierCommand::kRegisterPrivateExpedited) == 0 &&
          art::membarrier(art::MembarrierCommand::kPrivateExpedited) == 0, "publish memory barrier");
    check(art::membarrier(art::MembarrierCommand::kGlobal) == -1 && errno == ENOSYS, "unsupported barrier remains explicit");
    std::printf("{\"passed\":true,\"repeat_rounds\":64,\"handled_access_violations\":%u,"
                "\"windows_context\":true,\"nested_fault_chaining\":true,\"shutdown_drains_callbacks\":true,"
                "\"native_art_tls\":true,\"parallel_fault_workers\":8,"
                "\"art_vm_created\":false,\"java_executed\":false}\n", handled.load());
}
