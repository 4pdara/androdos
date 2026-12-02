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
    uintptr_t art_begin;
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
// The pthread must remain alive throughout the query. The handle stays borrowed.
unsigned long ThreadCpuNanoseconds(pthread_t thread, uint64_t* value) noexcept;
}  // namespace art::windows
