#pragma once
#include <cstddef>
#include <cstdint>
#include <pthread.h>

namespace art::windows {
struct StackBounds {
    uintptr_t reserved_begin;
    uintptr_t end;
    uintptr_t committed_begin;
    uintptr_t guard_begin;
    size_t guard_size;
};

// Query the calling thread without consuming or changing its moving guard page.
unsigned long CurrentStackBounds(StackBounds* bounds) noexcept;
// The pthread must remain alive throughout the query. The handle stays borrowed.
unsigned long ThreadCpuNanoseconds(pthread_t thread, uint64_t* value) noexcept;
}  // namespace art::windows
