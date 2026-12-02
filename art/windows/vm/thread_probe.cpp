#include "thread_platform.h"
#include "wait_platform.h"
#include <windows.h>
#include <malloc.h>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <cerrno>
#include <initializer_list>

namespace {
void check(bool condition, const char* name) {
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", name);
        std::exit(1);
    }
}

art::windows::StackBounds inspect_stack() {
    art::windows::StackBounds bounds{};
    check(art::windows::CurrentStackBounds(&bounds) == ERROR_SUCCESS, "native stack query");
    unsigned char marker;
    const auto sp = reinterpret_cast<uintptr_t>(&marker);
    check(bounds.reserved_begin < bounds.committed_begin && bounds.committed_begin < sp &&
          sp < bounds.end, "stack contains current frame and reserved space");
    check(bounds.guard_begin >= bounds.committed_begin && bounds.guard_size > 0 &&
          bounds.guard_begin + bounds.guard_size <= sp, "guard below current frame");
    MEMORY_BASIC_INFORMATION guard{};
    check(VirtualQuery(reinterpret_cast<void*>(bounds.guard_begin), &guard, sizeof(guard)) != 0 &&
          (guard.Protect & PAGE_GUARD) != 0, "operating system guard preserved");
    return bounds;
}

__attribute__((noinline)) void grow_stack(const art::windows::StackBounds& before) {
    constexpr size_t bytes = 192 * 1024;
    auto* memory = static_cast<volatile unsigned char*>(_alloca(bytes));
    for (size_t offset = 0; offset < bytes; offset += 4096) memory[offset] = 73;
    const auto after = inspect_stack();
    check(after.reserved_begin == before.reserved_begin && after.end == before.end &&
          after.committed_begin <= before.committed_begin && after.guard_begin < before.guard_begin,
          "stack growth preserves reservation and moves guard");
    check(memory[bytes - 4096] == 73, "grown stack memory retained");
}

void* worker(void*) {
    const auto before = inspect_stack();
    grow_stack(before);
    uint64_t start = 0, stop = 0;
    check(art::windows::ThreadCpuNanoseconds(pthread_self(), &start) == 0, "initial worker CPU time");
    const auto deadline = GetTickCount64() + 5000;
    volatile uint64_t accumulator = 1;
    do {
        for (size_t i = 0; i < 100000; ++i) accumulator = accumulator * 1664525 + 1013904223;
        check(art::windows::ThreadCpuNanoseconds(pthread_self(), &stop) == 0, "worker CPU time");
        check(GetTickCount64() < deadline, "CPU accounting advances before timeout");
    } while (stop < start + 10000000);
    check(stop >= start, "monotonic CPU time");
    return nullptr;
}

struct WaitGroup {
    alignas(4) volatile int word = 0;
    std::atomic<unsigned> ready{0};
};

void* waiter(void* argument) {
    auto& group = *static_cast<WaitGroup*>(argument);
    group.ready.fetch_add(1);
    const timespec timeout{2, 0};
    while (InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(&group.word), 0, 0) == 0) {
        const int status = art::windows::Wait(&group.word, 0, &timeout);
        check(status == 0 || errno == EAGAIN, "wake reaches waiting worker");
    }
    return nullptr;
}

void wait_checks() {
    alignas(4) volatile int word = 0;
    const timespec invalid{0, 1000000000};
    check(art::windows::Wait(&word, 0, &invalid) == -1 && errno == EINVAL, "invalid wait timeout");
    check(art::windows::Wait(&word, 1, nullptr) == -1 && errno == EAGAIN, "wait value mismatch");
    const timespec timeout{0, 20000000};
    const auto start = GetTickCount64();
    check(art::windows::Wait(&word, 0, &timeout) == -1 && errno == ETIMEDOUT, "wait timeout");
    check(GetTickCount64() - start >= 20, "wait preserves relative deadline");
    for (const unsigned count : {1u, 8u}) {
        WaitGroup group;
        pthread_t threads[8]{};
        for (unsigned i = 0; i < count; ++i) {
            check(pthread_create(&threads[i], nullptr, waiter, &group) == 0, "create waiter");
        }
        const auto deadline = GetTickCount64() + 5000;
        while (group.ready.load() != count) {
            check(GetTickCount64() < deadline, "waiters register before timeout");
            Sleep(1);
        }
        Sleep(30);
        InterlockedExchange(reinterpret_cast<volatile LONG*>(&group.word), 1);
        art::windows::Wake(&group.word, count > 1);
        for (unsigned i = 0; i < count; ++i) check(pthread_join(threads[i], nullptr) == 0, "join waiter");
    }
}
}  // namespace

int main() {
    check(art::windows::CurrentStackBounds(nullptr) == ERROR_INVALID_PARAMETER, "null stack output");
    check(art::windows::ThreadCpuNanoseconds(pthread_self(), nullptr) == ERROR_INVALID_PARAMETER,
          "null CPU output");
    const auto main_stack = inspect_stack();
    for (unsigned i = 0; i < 8; ++i) {
        pthread_t thread;
        // Use the image's reserved/committed sizes. An explicit winpthreads
        // stack size sets initial commitment and would hide demand growth.
        check(pthread_create(&thread, nullptr, worker, nullptr) == 0, "create worker");
        check(pthread_join(thread, nullptr) == 0, "join worker");
    }
    const auto after = inspect_stack();
    check(after.reserved_begin == main_stack.reserved_begin && after.end == main_stack.end,
          "worker stacks separate from main stack");
    wait_checks();
    std::puts("{\"passed\":true,\"worker_rounds\":8,\"native_stack_growth\":true,"
              "\"guard_preserved\":true,\"thread_cpu_accounting\":true,"
              "\"address_wait_wake\":true,"
              "\"art_vm_created\":false,\"java_executed\":false}");
}
