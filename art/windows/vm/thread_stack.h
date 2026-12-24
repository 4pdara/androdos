#pragma once
#include <windows.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>

// How much of its stack reservation a thread was made with.
//
// An app's main thread is the program's first thread and has Android's 8 MB of stack, the size in the program's header
// (engine/CMakeLists.txt, /STACK). Windows takes that size as the least reservation of every other thread as well, and
// commits at a thread's start what its maker asked for. ART (CommitStackForImplicitChecks) and the ELF libraries'
// runtime (commit_thread_stack) commit the whole stack of a thread, so they take this size and not the reservation:
// with the reservation every thread of an app took 8 MB of the PC's memory.
namespace androdos_stack {
// The thread that loaded the module that asks: the engine loads the runtime on its first thread.
inline const DWORD main_thread = GetCurrentThreadId();

struct Stack {
    uintptr_t low, high;  // what to use: [low, high)
};

// The calling thread's: the whole reservation for the main thread, else what the thread was made with in whole
// megabytes, at least one. The answer stays the same after either of the two has committed it.
inline Stack current() noexcept {
    ULONG_PTR low = 0, high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    if (GetCurrentThreadId() == main_thread) return {low, high};
    size_t committed = 0;
    bool found = false;
    for (uintptr_t at = low; at < high;) {
        MEMORY_BASIC_INFORMATION region{};
        if (VirtualQuery(reinterpret_cast<void*>(at), &region, sizeof(region)) == 0) return {low, high};
        const uintptr_t end = std::min<uintptr_t>(high, reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize);
        found = found || region.State == MEM_COMMIT;
        if (found && (region.Protect & PAGE_GUARD) == 0) committed += end - at;
        at = end;
    }
    constexpr size_t unit = 1024 * 1024;
    const size_t size = std::max(unit, (committed + unit - 1) / unit * unit);
    return {size < high - low ? high - size : low, high};
}
}  // namespace androdos_stack
