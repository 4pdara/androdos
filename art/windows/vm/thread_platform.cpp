#include "thread_platform.h"
#include <windows.h>
#include <limits>

namespace art::windows {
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
    StackBounds result{allocation, stack_end, stack_end, 0, 0};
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
    *bounds = result;
    return ERROR_SUCCESS;
}

unsigned long ThreadCpuNanoseconds(pthread_t thread, uint64_t* value) noexcept {
    if (value == nullptr) return ERROR_INVALID_PARAMETER;
    HANDLE handle = pthread_gethandle(thread);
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
