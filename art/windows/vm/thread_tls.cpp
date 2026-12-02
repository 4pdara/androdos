#include "thread_tls.h"
#include <windows.h>
#include <atomic>

namespace {
INIT_ONCE initialized = INIT_ONCE_STATIC_INIT;
std::atomic<DWORD> slot{TLS_OUT_OF_INDEXES};
static_assert(decltype(slot)::is_always_lock_free);

BOOL CALLBACK Initialize(INIT_ONCE*, void*, void**) {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&Initialize), &module)) return FALSE;
    const DWORD allocated = TlsAlloc();
    if (allocated == TLS_OUT_OF_INDEXES) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    slot.store(allocated, std::memory_order_release);
    return TRUE;
}
}  // namespace

namespace art::windows {
unsigned long InitializeThreadTls() noexcept {
    return InitOnceExecuteOnce(&initialized, Initialize, nullptr, nullptr) ? ERROR_SUCCESS : GetLastError();
}

unsigned long SetCurrentArtThread(void* thread) noexcept {
    const auto index = slot.load(std::memory_order_acquire);
    if (index == TLS_OUT_OF_INDEXES) return ERROR_INVALID_STATE;
    return TlsSetValue(index, thread) ? ERROR_SUCCESS : GetLastError();
}

void* CurrentArtThread() noexcept {
    const auto index = slot.load(std::memory_order_acquire);
    if (index == TLS_OUT_OF_INDEXES) return nullptr;
    const DWORD saved = GetLastError();
    void* thread = TlsGetValue(index);
    SetLastError(saved);
    return thread;
}
}  // namespace art::windows
