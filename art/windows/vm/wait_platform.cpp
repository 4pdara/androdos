#include "wait_platform.h"
#include <windows.h>
#include <cerrno>
#include <cstdint>
#include <limits>

namespace art::windows {
int Wait(volatile int* address, int expected, const timespec* relative_timeout) noexcept {
    if (address == nullptr || reinterpret_cast<uintptr_t>(address) % alignof(int) != 0) {
        errno = EINVAL;
        return -1;
    }
    uint64_t deadline = 0;
    if (relative_timeout != nullptr) {
        if (relative_timeout->tv_sec < 0 || relative_timeout->tv_nsec < 0 ||
            relative_timeout->tv_nsec >= 1000000000) {
            errno = EINVAL;
            return -1;
        }
        const auto seconds = static_cast<uint64_t>(relative_timeout->tv_sec);
        const auto partial = (static_cast<uint64_t>(relative_timeout->tv_nsec) + 999999) / 1000000;
        const auto now = GetTickCount64();
        constexpr auto maximum = std::numeric_limits<uint64_t>::max();
        if (seconds > (maximum - now - partial) / 1000) {
            errno = EINVAL;
            return -1;
        }
        deadline = now + seconds * 1000 + partial;
    }
    // Preserve the mismatch result ART expects before entering the OS wait.
    if (InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(address), 0, 0) != expected) {
        errno = EAGAIN;
        return -1;
    }
    for (;;) {
        DWORD timeout = INFINITE;
        if (relative_timeout != nullptr) {
            const auto now = GetTickCount64();
            const auto remaining = deadline > now ? deadline - now : 0;
            timeout = static_cast<DWORD>(remaining < INFINITE ? remaining : INFINITE - 1);
        }
        if (WaitOnAddress(address, &expected, sizeof(expected), timeout)) return 0;
        const auto error = GetLastError();
        if (error != ERROR_TIMEOUT) {
            errno = error == ERROR_INVALID_PARAMETER ? EINVAL : EIO;
            return -1;
        }
        if (relative_timeout != nullptr && GetTickCount64() >= deadline) {
            errno = ETIMEDOUT;
            return -1;
        }
    }
}

int WaitUntil(volatile int* address, int expected, const timespec* absolute_timeout) noexcept {
    if (address == nullptr || reinterpret_cast<uintptr_t>(address) % alignof(int) != 0 ||
        absolute_timeout == nullptr || absolute_timeout->tv_sec < 0 || absolute_timeout->tv_nsec < 0 ||
        absolute_timeout->tv_nsec >= 1000000000) {
        errno = EINVAL;
        return -1;
    }
    for (;;) {
        if (InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(address), 0, 0) != expected) {
            errno = EAGAIN;
            return -1;
        }
        FILETIME native_time{};
        GetSystemTimePreciseAsFileTime(&native_time);
        const uint64_t ticks = (uint64_t{native_time.dwHighDateTime} << 32) | native_time.dwLowDateTime;
        const int64_t seconds = static_cast<int64_t>(ticks / 10000000) - 11644473600LL;
        const int64_t nanos = static_cast<int64_t>(ticks % 10000000) * 100;
        if (absolute_timeout->tv_sec < seconds ||
            (absolute_timeout->tv_sec == seconds && absolute_timeout->tv_nsec <= nanos)) {
            errno = ETIMEDOUT;
            return -1;
        }
        // Recheck the realtime clock at least every 20 ms, including after clock
        // adjustments. A chunk timeout is not a Java parkUntil timeout.
        int64_t remaining = 20000000;
        if (absolute_timeout->tv_sec == seconds || absolute_timeout->tv_sec == seconds + 1) {
            const int64_t delta = (absolute_timeout->tv_sec - seconds) * 1000000000 +
                                  absolute_timeout->tv_nsec - nanos;
            if (delta < remaining) remaining = delta;
        }
        const timespec chunk{0, static_cast<long>(remaining)};
        const int result = Wait(address, expected, &chunk);
        if (result == 0 || errno != ETIMEDOUT) return result;
    }
}

void Wake(volatile int* address, bool all) noexcept {
    if (all) {
        WakeByAddressAll(const_cast<int*>(address));
    } else {
        WakeByAddressSingle(const_cast<int*>(address));
    }
}
}  // namespace art::windows
