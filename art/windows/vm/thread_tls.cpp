#include "thread_tls.h"
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <vector>

// A6 M0 (art/windows/A6-PERFORMANCE.md): the current ART Thread* lives in a
// fixed TEB TLS slot, index 63, read as %gs:0x1678 (TEB.TlsSlots[63]). One
// load from the TEB replaces the PE TLS chain (_tls_index, ThreadLocalStorage
// pointer, module block, section offset). GS stays the Windows TEB; FS is not
// used (Windows resets it on every context switch). The slot is reserved
// once with TlsAlloc and kept for the process lifetime.
namespace {
constexpr DWORD kThreadSlot = 63;
constexpr unsigned long kThreadSlotOffset = 0x1480 + kThreadSlot * 8;
INIT_ONCE initialized = INIT_ONCE_STATIC_INIT;
std::atomic<bool> ready{false};
static_assert(decltype(ready)::is_always_lock_free);

// TlsAlloc hands out the lowest free index: take indices up to 63, keep 63,
// give the others back. If 63 is already taken, fail closed.
bool reserve_slot() {
    std::vector<DWORD> lower;
    DWORD reserved = TLS_OUT_OF_INDEXES;
    for (;;) {
        const DWORD index = TlsAlloc();
        if (index == TLS_OUT_OF_INDEXES) break;
        if (index == kThreadSlot) { reserved = index; break; }
        if (index > kThreadSlot) { TlsFree(index); break; }
        lower.push_back(index);
    }
    for (const DWORD index : lower) TlsFree(index);
    return reserved == kThreadSlot;
}

BOOL CALLBACK Initialize(INIT_ONCE*, void*, void**) {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&Initialize), &module)) return FALSE;
    if (!reserve_slot()) { SetLastError(ERROR_NO_MORE_ITEMS); return FALSE; }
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
    __writegsqword(kThreadSlotOffset, reinterpret_cast<unsigned long long>(thread));
    return ERROR_SUCCESS;
}

// A direct TEB read: no TlsGetValue (which resets the last error).
void* CurrentArtThread() noexcept {
    if (!ready.load(std::memory_order_acquire)) return nullptr;
    return reinterpret_cast<void*>(__readgsqword(kThreadSlotOffset));
}
}  // namespace art::windows
