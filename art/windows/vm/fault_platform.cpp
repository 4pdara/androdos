#include "fault_platform.h"
#include <windows.h>
#include <atomic>
#include <mutex>

namespace {
std::mutex lifecycle;
std::atomic<art::windows::FaultCallback> callback{nullptr};
static_assert(decltype(callback)::is_always_lock_free);
std::atomic<unsigned> active_calls{0};
static_assert(sizeof(active_calls) == sizeof(unsigned) && decltype(active_calls)::is_always_lock_free);
void* registration = nullptr;
// Compile this unit with native PE TLS. A fault must never allocate an
// emulated-TLS entry or acquire its heap locks to check for nested delivery.
thread_local bool delivering = false;

struct ActiveDelivery {
    ActiveDelivery() { active_calls.fetch_add(1); }
    ~ActiveDelivery() {
        delivering = false;
        active_calls.fetch_sub(1);
        WakeByAddressAll(&active_calls);
    }
};

struct PreserveLastError {
    DWORD saved = GetLastError();
    ~PreserveLastError() { SetLastError(saved); }
};

LONG CALLBACK DispatchException(EXCEPTION_POINTERS* exception) {
    PreserveLastError preserve_error;
    const auto* record = exception->ExceptionRecord;
    if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
        (record->ExceptionFlags & EXCEPTION_NONCONTINUABLE) != 0 ||
        record->NumberParameters < 2 || delivering) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    ActiveDelivery active;
    const auto handler = callback.load();
    if (handler == nullptr) return EXCEPTION_CONTINUE_SEARCH;
    siginfo_t info{SIGSEGV, static_cast<int>(record->ExceptionInformation[0]),
                   reinterpret_cast<void*>(record->ExceptionInformation[1]), record->ExceptionCode};
    delivering = true;
    const bool handled = handler(SIGSEGV, &info, exception->ContextRecord);
    return handled ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}
}  // namespace

namespace art::windows {
unsigned long InstallFaultHandler(FaultCallback handler) noexcept {
    if (handler == nullptr) return ERROR_INVALID_PARAMETER;
    if (delivering) return ERROR_BUSY;
    std::lock_guard lock(lifecycle);
    if (registration != nullptr) return ERROR_ALREADY_EXISTS;
    if (active_calls.load() != 0) return ERROR_BUSY;
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&DispatchException), &module)) {
        return GetLastError();
    }
    callback.store(handler);
    registration = AddVectoredExceptionHandler(1, DispatchException);
    if (registration == nullptr) {
        const auto error = GetLastError();
        callback.store(nullptr);
        return error == ERROR_SUCCESS ? ERROR_NOT_ENOUGH_MEMORY : error;
    }
    return ERROR_SUCCESS;
}

unsigned long RemoveFaultHandler() noexcept {
    if (delivering) return ERROR_BUSY;
    std::lock_guard lock(lifecycle);
    callback.store(nullptr);
    if (registration != nullptr) {
        if (RemoveVectoredExceptionHandler(registration) == 0) return ERROR_INVALID_HANDLE;
        registration = nullptr;
    }
    // Sequential consistency makes an old callback load visible through its
    // preceding active-count increment before shutdown can observe zero.
    for (unsigned count = active_calls.load(); count != 0; count = active_calls.load()) {
        if (!WaitOnAddress(&active_calls, &count, sizeof(count), INFINITE)) {
            const auto error = GetLastError();
            return error == ERROR_SUCCESS ? ERROR_GEN_FAILURE : error;
        }
    }
    return ERROR_SUCCESS;
}
}  // namespace art::windows
