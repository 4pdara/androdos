#include "thread_platform.h"
#include "thread_stack.h"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <atomic>
#include <limits>

namespace art::windows {
size_t NativePageSize() noexcept {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
}

namespace {
std::atomic<void (*)()> g_thread_end_hook{nullptr};
}
void SetThreadEndHook(void (*hook)()) noexcept { g_thread_end_hook.store(hook, std::memory_order_release); }
void RunThreadEndHook() noexcept {
    if (void (*const hook)() = g_thread_end_hook.load(std::memory_order_acquire)) hook();
}

unsigned long QueryThreadSnapshot(uint64_t tid, ThreadSnapshot* snapshot) noexcept {
    if (snapshot == nullptr || tid > MAXDWORD) return ERROR_INVALID_PARAMETER;
    HANDLE thread = tid == 0 ? GetCurrentThread() :
        OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(tid));
    if (thread == nullptr) return GetLastError();
    const DWORD owner = GetProcessIdOfThread(thread);
    if (owner != GetCurrentProcessId()) {
        const DWORD error = owner == 0 ? GetLastError() : ERROR_ACCESS_DENIED;
        if (tid != 0) CloseHandle(thread);
        return error;
    }
    const int priority = GetThreadPriority(thread);
    DWORD error = priority == THREAD_PRIORITY_ERROR_RETURN ? GetLastError() : ERROR_SUCCESS;
    FILETIME created{}, exited{}, kernel{}, user{};
    if (error == ERROR_SUCCESS && !GetThreadTimes(thread, &created, &exited, &kernel, &user)) error = GetLastError();
    if (tid != 0) CloseHandle(thread);
    if (error != ERROR_SUCCESS) return error;
    *snapshot = {priority, (uint64_t{kernel.dwHighDateTime} << 32) | kernel.dwLowDateTime,
                          (uint64_t{user.dwHighDateTime} << 32) | user.dwLowDateTime};
    return ERROR_SUCCESS;
}

unsigned long SetJavaThreadPriority(uint64_t tid, int priority) noexcept {
    if (tid > MAXDWORD || priority < 1 || priority > 10) return ERROR_INVALID_PARAMETER;
    HANDLE thread = tid == 0 ? GetCurrentThread() :
        OpenThread(THREAD_QUERY_LIMITED_INFORMATION | THREAD_SET_INFORMATION, FALSE, static_cast<DWORD>(tid));
    if (thread == nullptr) return GetLastError();
    DWORD error = ERROR_SUCCESS;
    const DWORD owner = GetProcessIdOfThread(thread);
    if (owner != GetCurrentProcessId()) error = owner == 0 ? GetLastError() : ERROR_ACCESS_DENIED;
    // Same five non-realtime Windows levels as the existing Palette backend.
    constexpr int levels[] = {-2, -2, -1, -1, 0, 1, 1, 2, 2, 2};
    if (error == ERROR_SUCCESS && !SetThreadPriority(thread, levels[priority - 1])) error = GetLastError();
    if (tid != 0) CloseHandle(thread);
    return error;
}

unsigned long GetJavaThreadPriority(uint64_t tid, int* priority) noexcept {
    if (priority == nullptr) return ERROR_INVALID_PARAMETER;
    ThreadSnapshot snapshot{};
    const auto error = QueryThreadSnapshot(tid, &snapshot);
    if (error != 0) return error;
    const int actual = snapshot.priority;
    *priority = actual <= -2 ? 1 : actual == -1 ? 3 : actual == 0 ? 5 : actual == 1 ? 6 : 8;
    return ERROR_SUCCESS;
}

int NativeThreadPriority(uint64_t tid) noexcept {
    ThreadSnapshot snapshot{};
    return QueryThreadSnapshot(tid, &snapshot) == 0 ? snapshot.priority : THREAD_PRIORITY_ERROR_RETURN;
}

bool IsLowPriorityThread(uint64_t tid) noexcept {
    ThreadSnapshot snapshot{};
    return QueryThreadSnapshot(tid, &snapshot) == 0 && snapshot.priority < THREAD_PRIORITY_NORMAL;
}

unsigned long EnumerateProcessThreads(std::vector<uint32_t>* tids) {
    if (tids == nullptr) return ERROR_INVALID_PARAMETER;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return GetLastError();
    struct CloseSnapshot {
        HANDLE handle;
        ~CloseSnapshot() { CloseHandle(handle); }
    } close_snapshot{snapshot};
    std::vector<uint32_t> result;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    BOOL available = Thread32First(snapshot, &entry);
    DWORD error = available ? ERROR_SUCCESS : GetLastError();
    while (available) {
        if (entry.th32OwnerProcessID == GetCurrentProcessId()) result.push_back(entry.th32ThreadID);
        entry.dwSize = sizeof(entry);
        available = Thread32Next(snapshot, &entry);
        if (!available) error = GetLastError();
    }
    if (error != ERROR_NO_MORE_FILES) return error == 0 ? ERROR_GEN_FAILURE : error;
    *tids = std::move(result);
    return ERROR_SUCCESS;
}

unsigned long EnsureExceptionStackReserve(size_t bytes, size_t* actual) noexcept {
    if (actual == nullptr || bytes > MAXDWORD) return ERROR_INVALID_PARAMETER;
    ULONG requested = static_cast<ULONG>(bytes);
    if (!SetThreadStackGuarantee(&requested)) return GetLastError();
    ULONG guaranteed = 0;
    if (!SetThreadStackGuarantee(&guaranteed)) return GetLastError();
    *actual = guaranteed;
    return ERROR_SUCCESS;
}

unsigned long CurrentStackBounds(StackBounds* bounds) noexcept {
    if (bounds == nullptr) return ERROR_INVALID_PARAMETER;
    ULONG_PTR committed_limit = 0, stack_end = 0;
    GetCurrentThreadStackLimits(&committed_limit, &stack_end);
    unsigned char stack_marker;
    MEMORY_BASIC_INFORMATION region{};
    if (VirtualQuery(&stack_marker, &region, sizeof(region)) == 0) return GetLastError();
    const auto allocation = reinterpret_cast<uintptr_t>(region.AllocationBase);
    const auto current = reinterpret_cast<uintptr_t>(&stack_marker);
    if (allocation >= stack_end || current < allocation || current >= stack_end) return ERROR_INVALID_DATA;
    size_t guaranteed = 0;
    const auto error = EnsureExceptionStackReserve(0, &guaranteed);
    if (error != 0) return error;
    SYSTEM_INFO system_info{};
    GetSystemInfo(&system_info);
    const auto page = static_cast<size_t>(system_info.dwPageSize);
    if (page == 0 || page >= stack_end - allocation ||
        guaranteed >= stack_end - allocation - page) return ERROR_STACK_OVERFLOW;
    // Keep the terminal OS guard page and guaranteed exception headroom below
    // the range advertised to ART. ART adds its own overflow-throw reserve.
    StackBounds result{allocation, stack_end, stack_end, 0, 0, guaranteed,
                       allocation + page + guaranteed};
    uintptr_t cursor = allocation;
    while (cursor < stack_end) {
        if (VirtualQuery(reinterpret_cast<void*>(cursor), &region, sizeof(region)) == 0) return GetLastError();
        const auto base = reinterpret_cast<uintptr_t>(region.BaseAddress);
        if (region.AllocationBase != reinterpret_cast<void*>(allocation) || base != cursor ||
            region.RegionSize == 0 || region.RegionSize > stack_end - cursor) return ERROR_INVALID_DATA;
        if (region.State == MEM_COMMIT && result.committed_begin == stack_end) result.committed_begin = cursor;
        if ((region.Protect & PAGE_GUARD) != 0) {
            if (result.guard_size != 0) return ERROR_INVALID_DATA;
            result.guard_begin = cursor;
            result.guard_size = region.RegionSize;
        }
        cursor += region.RegionSize;
    }
    if (result.committed_begin > current || committed_limit > current) return ERROR_INVALID_DATA;
    // ART commits all it is told of, so a thread that reserves more than it was made with is told of its own size.
    const auto own = androdos_stack::current().low;
    if (own > allocation && own + page + guaranteed < current) result.art_begin = own + page + guaranteed;
    *bounds = result;
    return ERROR_SUCCESS;
}

namespace {
std::atomic<uint64_t> prepared_threads{0}, committed_reserve{0}, released_guard{0};
}

StackCommitStats CurrentStackCommitStats() noexcept {
    return {prepared_threads.load(), committed_reserve.load(), released_guard.load()};
}

unsigned long CommitStackForImplicitChecks(uintptr_t protected_begin, size_t protected_size) noexcept {
    StackBounds bounds{};
    const auto error = CurrentStackBounds(&bounds);
    if (error != 0) return error;
    const size_t page = NativePageSize();
    unsigned char marker;
    const auto current = reinterpret_cast<uintptr_t>(&marker) & ~(uintptr_t{page} - 1);
    if (page == 0 || protected_size == 0 || protected_begin % page != 0 || protected_size % page != 0 ||
        protected_begin < bounds.reserved_begin + page || protected_size > current - protected_begin ||
        protected_begin + protected_size >= current) return ERROR_INVALID_PARAMETER;
    // Commit every reserved page and drop the guard page between the protected
    // region and the stack base; pages above the current frame are committed already.
    for (uintptr_t cursor = protected_begin; cursor < bounds.end;) {
        MEMORY_BASIC_INFORMATION region{};
        if (VirtualQuery(reinterpret_cast<void*>(cursor), &region, sizeof(region)) == 0) return GetLastError();
        const auto end = std::min<uintptr_t>(reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize,
                                             bounds.end);
        if (region.AllocationBase != reinterpret_cast<void*>(bounds.reserved_begin) || end <= cursor)
            return ERROR_INVALID_DATA;
        if (region.State == MEM_RESERVE) {
            if (VirtualAlloc(reinterpret_cast<void*>(cursor), end - cursor, MEM_COMMIT, PAGE_READWRITE) == nullptr)
                return GetLastError();
            committed_reserve.fetch_add(end - cursor);
        } else if (region.State == MEM_COMMIT && (region.Protect & PAGE_GUARD) != 0) {
            DWORD old = 0;
            if (!VirtualProtect(reinterpret_cast<void*>(cursor), end - cursor, PAGE_READWRITE, &old))
                return GetLastError();
            released_guard.fetch_add(end - cursor);
        }
        cursor = end;
    }
    // The committed stack now reaches protected_begin. Exception dispatch rejects an
    // RSP below StackLimit; the protected region itself is never a frame's RSP.
    // NT_TIB.Self (%gs:0x30) is the TEB's own address; NtCurrentTeb() trips GCC's
    // -Warray-bounds when it is inlined.
    NT_TIB* tib = nullptr;
    asm volatile("movq %%gs:0x30, %0" : "=r"(tib));
    tib->StackLimit = reinterpret_cast<void*>(protected_begin);
    prepared_threads.fetch_add(1);
    return SetStackRegionAccess(protected_begin, protected_size, false);
}

unsigned long SetStackRegionAccess(uintptr_t begin, size_t size, bool accessible) noexcept {
    DWORD old = 0;
    return VirtualProtect(reinterpret_cast<void*>(begin), size, accessible ? PAGE_READWRITE : PAGE_NOACCESS, &old)
        ? ERROR_SUCCESS : GetLastError();
}

unsigned long ThreadCpuNanoseconds(pthread_t thread, uint64_t* value) noexcept {
    if (value == nullptr) return ERROR_INVALID_PARAMETER;
    // Threads winpthreads did not start (attached Java threads) have no
    // pthread handle; the calling thread is always its own pseudo-handle
    // (CheckJNI times Get*Critical regions on the calling thread).
    HANDLE handle = pthread_equal(thread, pthread_self()) ? GetCurrentThread() : pthread_gethandle(thread);
    if (handle == nullptr) return ERROR_INVALID_HANDLE;
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetThreadTimes(handle, &created, &exited, &kernel, &user)) return GetLastError();
    const auto ticks = [](const FILETIME& time) {
        return (uint64_t{time.dwHighDateTime} << 32) | time.dwLowDateTime;
    };
    const uint64_t kernel_ticks = ticks(kernel), user_ticks = ticks(user);
    constexpr auto maximum = std::numeric_limits<uint64_t>::max();
    if (user_ticks > maximum - kernel_ticks || user_ticks + kernel_ticks > maximum / 100) return ERROR_ARITHMETIC_OVERFLOW;
    *value = (user_ticks + kernel_ticks) * 100;
    return ERROR_SUCCESS;
}
}  // namespace art::windows
