#include "thread_platform.h"
#include "wait_platform.h"
#include <windows.h>
#include <malloc.h>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <cerrno>
#include <initializer_list>
#include <algorithm>
#include <limits>

namespace {
void check(bool condition, const char* name) {
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", name);
        std::exit(1);
    }
}

pthread_key_t destructor_key;
std::atomic<unsigned> null_destructors{0}, live_destructors{0};
void key_destructor(void* value) {
    if(!value){++null_destructors;return;}
    check(value==&destructor_key,"pthread destructor retains the exact nonnull value");
    ++live_destructors;
}
void* key_worker(void* clear) {
    check(pthread_setspecific(destructor_key,&destructor_key)==0,"set pthread destructor value");
    if(clear)check(pthread_setspecific(destructor_key,nullptr)==0,"clear pthread destructor value");
    return nullptr;
}
unsigned destructor_checks() {
    check(pthread_key_create(&destructor_key,key_destructor)==0,"create pthread destructor key");
    pthread_t worker;
    check(pthread_create(&worker,nullptr,key_worker,&destructor_key)==0 && pthread_join(worker,nullptr)==0,
          "exit a thread after clearing its key");
    check(live_destructors.load()==0 && null_destructors.load()<=1,"cleared key never receives a stale attachment");
    const auto null_count=null_destructors.load();
    check(pthread_create(&worker,nullptr,key_worker,nullptr)==0 && pthread_join(worker,nullptr)==0,
          "exit a thread retaining its key");
    check(live_destructors.load()==1 && null_destructors.load()==null_count,"nonnull destructor still runs exactly once");
    check(pthread_key_delete(destructor_key)==0,"delete pthread destructor key");
    return null_count;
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

// What ART does with a thread it starts or attaches: all it is told of becomes committed.
void* art_worker(void* argument) {
    const size_t wanted = *static_cast<const size_t*>(argument);
    const auto before = inspect_stack();
    const size_t told = before.end - before.art_begin;
    check(told < wanted && told + 256 * 1024 > wanted, "a thread's stack for ART is the size it was made with");
    check(before.end - before.reserved_begin >= 8 * 1024 * 1024, "a thread reserves the program's size");
    constexpr size_t protect = 16 * 1024;
    check(art::windows::CommitStackForImplicitChecks(before.art_begin, protect) == 0, "commit a thread's stack");
    size_t committed = 0;
    for (uintptr_t at = before.reserved_begin; at < before.end;) {
        MEMORY_BASIC_INFORMATION region{};
        check(VirtualQuery(reinterpret_cast<void*>(at), &region, sizeof(region)) != 0, "walk a thread's stack");
        if (region.State == MEM_COMMIT) committed += region.RegionSize;
        at = reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize;
    }
    check(committed <= wanted, "a thread commits no more than it was made with");
    art::windows::StackBounds after{};
    check(art::windows::CurrentStackBounds(&after) == 0 && after.art_begin == before.art_begin, "the size stays after the commit");
    check(art::windows::SetStackRegionAccess(before.art_begin, protect, true) == 0, "open the protected region");
    return nullptr;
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

timespec realtime_after(DWORD milliseconds) {
    FILETIME now{};
    GetSystemTimePreciseAsFileTime(&now);
    const uint64_t ticks = ((uint64_t{now.dwHighDateTime} << 32) | now.dwLowDateTime) +
                           uint64_t{milliseconds} * 10000;
    return {static_cast<time_t>(ticks / 10000000 - 11644473600ULL),
            static_cast<long>(ticks % 10000000 * 100)};
}

struct HeldThread {
    HANDLE ready;
    HANDLE release;
    DWORD tid = 0;
};

void* held_worker(void* argument) {
    auto& held = *static_cast<HeldThread*>(argument);
    held.tid = GetCurrentThreadId();
    check(SetEvent(held.ready) != 0 && WaitForSingleObject(held.release, 5000) == WAIT_OBJECT_0,
          "held worker lifetime");
    return nullptr;
}

void exception_reserve_checks() {
    size_t guaranteed = 73;
    check(art::windows::EnsureExceptionStackReserve(0, nullptr) == ERROR_INVALID_PARAMETER,
          "null exception reserve output");
    check(art::windows::EnsureExceptionStackReserve(std::numeric_limits<size_t>::max(), &guaranteed) ==
          ERROR_INVALID_PARAMETER && guaranteed == 73, "invalid reserve size preserves output");
    check(art::windows::EnsureExceptionStackReserve(32 * 1024, &guaranteed) == 0 && guaranteed >= 32 * 1024,
          "native exception stack guarantee");
    ULONG native = 0;
    check(SetThreadStackGuarantee(&native) != 0 && native == guaranteed, "kernel reports exception reserve");
    const auto first = guaranteed;
    check(art::windows::EnsureExceptionStackReserve(32 * 1024, &guaranteed) == 0 && guaranteed == first,
          "exception reserve initialization is idempotent");
    const auto bounds = inspect_stack();
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    check(bounds.exception_reserve == guaranteed &&
          bounds.art_begin == bounds.reserved_begin + guaranteed + info.dwPageSize &&
          bounds.art_begin < bounds.guard_begin && bounds.art_begin < bounds.end,
          "ART stack view excludes native exception reserve and terminal guard");
}

void thread_query_checks() {
    art::windows::ThreadSnapshot snapshot{73, 17, 19};
    check(art::windows::QueryThreadSnapshot(0, nullptr) == ERROR_INVALID_PARAMETER,
          "null native thread snapshot");
    check(art::windows::QueryThreadSnapshot(UINT64_MAX, &snapshot) == ERROR_INVALID_PARAMETER &&
          snapshot.priority == 73 && snapshot.kernel_ticks_100ns == 17 && snapshot.user_ticks_100ns == 19,
          "invalid thread ID preserves output without narrowing");
    int java_priority = 73;
    check(art::windows::GetJavaThreadPriority(UINT64_MAX, &java_priority) == ERROR_INVALID_PARAMETER &&
          java_priority == 73, "invalid priority query preserves output");
    check(art::windows::SetJavaThreadPriority(0, 0) == ERROR_INVALID_PARAMETER &&
          art::windows::SetJavaThreadPriority(0, 11) == ERROR_INVALID_PARAMETER &&
          art::windows::SetJavaThreadPriority(UINT64_MAX, 5) == ERROR_INVALID_PARAMETER,
          "reject invalid Java priority and native thread ID");
    const int saved = GetThreadPriority(GetCurrentThread());
    check(saved != THREAD_PRIORITY_ERROR_RETURN, "initial Windows priority");
    constexpr int levels[] = {-2, -2, -1, -1, 0, 1, 1, 2, 2, 2};
    constexpr int canonical[] = {1, 1, 3, 3, 5, 6, 6, 8, 8, 8};
    for (int priority = 1; priority <= 10; ++priority) {
        check(art::windows::SetJavaThreadPriority(0, priority) == 0, "set native Java priority");
        check(GetThreadPriority(GetCurrentThread()) == levels[priority - 1], "Windows kernel priority changed");
        check(art::windows::GetJavaThreadPriority(GetCurrentThreadId(), &java_priority) == 0 &&
              java_priority == canonical[priority - 1], "canonical Java priority from native thread ID");
        check(art::windows::QueryThreadSnapshot(0, &snapshot) == 0 &&
              snapshot.priority == levels[priority - 1], "native thread snapshot priority");
    }
    check(SetThreadPriority(GetCurrentThread(), saved) != 0, "restore Windows priority");
    HeldThread held{CreateEventW(nullptr, TRUE, FALSE, nullptr), CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    check(held.ready != nullptr && held.release != nullptr, "create thread lifetime events");
    pthread_t worker;
    check(pthread_create(&worker, nullptr, held_worker, &held) == 0 &&
          WaitForSingleObject(held.ready, 5000) == WAIT_OBJECT_0, "start enumerated thread");
    std::vector<uint32_t> tids;
    check(art::windows::EnumerateProcessThreads(nullptr) == ERROR_INVALID_PARAMETER, "null thread enumeration output");
    check(art::windows::EnumerateProcessThreads(&tids) == 0 &&
          std::find(tids.begin(), tids.end(), GetCurrentThreadId()) != tids.end() &&
          std::find(tids.begin(), tids.end(), held.tid) != tids.end(), "enumerate main and held native thread");
    check(art::windows::QueryThreadSnapshot(held.tid, &snapshot) == 0, "query live worker by ID");
    check(art::windows::SetJavaThreadPriority(held.tid, 1) == 0 &&
          art::windows::IsLowPriorityThread(held.tid), "low-priority suspension timeout policy");
    check(art::windows::SetJavaThreadPriority(held.tid, 5) == 0 &&
          !art::windows::IsLowPriorityThread(held.tid), "normal-priority suspension timeout policy");
    check(SetEvent(held.release) != 0 && pthread_join(worker, nullptr) == 0, "finish enumerated worker");
    CloseHandle(held.ready);
    CloseHandle(held.release);
}

struct WaitGroup {
    alignas(4) volatile int word = 0;
    std::atomic<unsigned> ready{0};
    bool absolute = false;
};

void* waiter(void* argument) {
    auto& group = *static_cast<WaitGroup*>(argument);
    group.ready.fetch_add(1);
    const timespec timeout = group.absolute ? realtime_after(2000) : timespec{2, 0};
    while (InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(&group.word), 0, 0) == 0) {
        const int status = group.absolute ? art::windows::WaitUntil(&group.word, 0, &timeout) :
                                            art::windows::Wait(&group.word, 0, &timeout);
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
    const timespec expired{0, 0};
    check(art::windows::WaitUntil(&word, 0, nullptr) == -1 && errno == EINVAL &&
          art::windows::WaitUntil(&word, 0, &invalid) == -1 && errno == EINVAL,
          "invalid absolute deadline");
    check(art::windows::WaitUntil(&word, 1, &expired) == -1 && errno == EAGAIN,
          "absolute mismatch precedes expiry");
    check(art::windows::WaitUntil(&word, 0, &expired) == -1 && errno == ETIMEDOUT,
          "expired realtime deadline");
    const auto absolute = realtime_after(40);
    int result;
    do { result = art::windows::WaitUntil(&word, 0, &absolute); } while (result == 0);
    // A forward realtime adjustment may legitimately expire this wait early
    // in monotonic time. The contract is the wall-clock deadline below.
    check(errno == ETIMEDOUT, "absolute realtime deadline expires");
    const auto after = realtime_after(0);
    check(after.tv_sec > absolute.tv_sec ||
          (after.tv_sec == absolute.tv_sec && after.tv_nsec >= absolute.tv_nsec),
          "absolute wait does not expire before realtime deadline");
    for (const bool absolute_wait : {false, true}) {
      for (const unsigned count : {1u, 8u}) {
        WaitGroup group;
        group.absolute = absolute_wait;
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
}
}  // namespace

int main() {
    const auto null_destructor_count=destructor_checks();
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
    check(main_stack.end - main_stack.art_begin > 7 * 1024 * 1024, "the main thread has all of the program's stack");
    for (const size_t megabytes : {size_t{0}, size_t{1}, size_t{2}, size_t{3}}) {
        // 0: no size asked for. The others ask for 64 KB less, as ART's sizes are no whole megabytes either.
        const size_t wanted = std::max<size_t>(megabytes, 1) * 1024 * 1024;
        pthread_attr_t attributes;
        check(pthread_attr_init(&attributes) == 0 &&
              (megabytes == 0 || pthread_attr_setstacksize(&attributes, wanted - 64 * 1024) == 0), "stack size attribute");
        pthread_t thread;
        check(pthread_create(&thread, &attributes, art_worker, const_cast<size_t*>(&wanted)) == 0 && pthread_join(thread, nullptr) == 0,
              "run a thread as ART does");
        check(pthread_attr_destroy(&attributes) == 0, "destroy attributes");
    }
    const auto after = inspect_stack();
    check(after.reserved_begin == main_stack.reserved_begin && after.end == main_stack.end,
          "worker stacks separate from main stack");
    wait_checks();
    thread_query_checks();
    exception_reserve_checks();
    std::printf("{\"passed\":true,\"worker_rounds\":8,\"native_stack_growth\":true,"
              "\"guard_preserved\":true,\"thread_cpu_accounting\":true,"
              "\"address_wait_wake\":true,\"absolute_realtime_waits\":true,"
              "\"native_thread_enumeration\":true,\"java_priority_policy\":true,"
              "\"exception_stack_reserve\":true,\"art_stack_excludes_native_reserve\":true,"
              "\"pthread_destructor_checked\":true,\"pthread_null_destructor_callbacks\":%u,"
              "\"art_vm_created\":false,\"java_executed\":false}\n",null_destructor_count);
}
