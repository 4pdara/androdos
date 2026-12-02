#include "thread_tls.h"
#include <windows.h>
#include <atomic>

// C linkage gives the COFF assembly bridge a stable native PE TLS symbol.
// This is not a TEB field and neither FS nor GS is repurposed.
extern "C" {
thread_local void* androdos_art_current_thread = nullptr;
}

namespace {
INIT_ONCE initialized = INIT_ONCE_STATIC_INIT;
std::atomic<bool> ready{false};
static_assert(decltype(ready)::is_always_lock_free);

BOOL CALLBACK Initialize(INIT_ONCE*, void*, void**) {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&Initialize), &module)) return FALSE;
    ready.store(true, std::memory_order_release);
    return TRUE;
}
}  // namespace

namespace art::windows {
unsigned long InitializeThreadTls() noexcept {
    return InitOnceExecuteOnce(&initialized, Initialize, nullptr, nullptr) ? ERROR_SUCCESS : GetLastError();
}

unsigned long SetCurrentArtThread(void* thread) noexcept {
    if (!ready.load(std::memory_order_acquire)) return ERROR_INVALID_STATE;
    androdos_art_current_thread = thread;
    return ERROR_SUCCESS;
}

void* CurrentArtThread() noexcept {
    return androdos_art_current_thread;
}
}  // namespace art::windows
