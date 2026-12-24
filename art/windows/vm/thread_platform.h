#pragma once
#include <cstddef>
#include <cstdint>
#include <pthread.h>
#include <vector>

namespace art::windows {
size_t NativePageSize() noexcept;
struct StackBounds {
    uintptr_t reserved_begin;
    uintptr_t end;
    uintptr_t committed_begin;
    uintptr_t guard_begin;
    size_t guard_size;
    size_t exception_reserve;
    uintptr_t art_begin;  // the lowest address ART is told of; on the main thread close to reserved_begin
};

struct ThreadSnapshot {
    int priority;
    uint64_t kernel_ticks_100ns;
    uint64_t user_ticks_100ns;
};
// A zero ID queries the calling thread. Errors retain the caller's output.
unsigned long QueryThreadSnapshot(uint64_t tid, ThreadSnapshot* snapshot) noexcept;
unsigned long SetJavaThreadPriority(uint64_t tid, int priority) noexcept;
unsigned long GetJavaThreadPriority(uint64_t tid, int* priority) noexcept;
int NativeThreadPriority(uint64_t tid) noexcept;
bool IsLowPriorityThread(uint64_t tid) noexcept;
unsigned long EnumerateProcessThreads(std::vector<uint32_t>* tids);

// Windows owns this monotonic exception reserve until the OS thread exits.
// Zero bytes queries it without changing it; no separate ART mapping is created.
unsigned long EnsureExceptionStackReserve(size_t bytes, size_t* actual) noexcept;

// Query the calling thread without consuming or changing its moving guard page.
unsigned long CurrentStackBounds(StackBounds* bounds) noexcept;

// A6 M1: compiled code probes below RSP, past the moving guard page. Commit the
// calling thread's stack from protected_begin up to its base, drop the guard
// page, lower the TEB's StackLimit to protected_begin and make
// [protected_begin, protected_begin + protected_size) inaccessible.
unsigned long CommitStackForImplicitChecks(uintptr_t protected_begin, size_t protected_size) noexcept;
// Protect (accessible = false) or open ART's protected region of a committed stack.
unsigned long SetStackRegionAccess(uintptr_t begin, size_t size, bool accessible) noexcept;
// Process totals of CommitStackForImplicitChecks: threads prepared, bytes that were
// still reserved (not committed) and guard-page bytes made ordinary stack.
struct StackCommitStats {
    uint64_t threads;
    uint64_t reserved_bytes_committed;
    uint64_t guard_bytes_released;
};
StackCommitStats CurrentStackCommitStats() noexcept;
// Runs at the end of every thread that java.lang.Thread started, after ART has let go of it and in
// ordinary code (not under the loader's lock): the app's C library ends there as in pthread_exit.
void SetThreadEndHook(void (*hook)()) noexcept;
void RunThreadEndHook() noexcept;
// The pthread must remain alive throughout the query. The handle stays borrowed.
unsigned long ThreadCpuNanoseconds(pthread_t thread, uint64_t* value) noexcept;
}  // namespace art::windows
