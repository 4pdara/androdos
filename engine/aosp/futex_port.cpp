#include "private/bionic_futex.h"
#include "resource.h"
#include <errno.h>
extern "C" {
uint32_t androdos_aosp_wait_calls = 0;
uint32_t androdos_aosp_wake_calls = 0;
}
int __futex_wait_ex(volatile void* address, bool shared, int expected, bool realtime, const timespec* deadline) {
    if (shared) return -ENOSYS;
    if (deadline && (deadline->tv_nsec < 0 || deadline->tv_nsec >= 1000000000 ||
        deadline->tv_sec > (INT64_MAX - deadline->tv_nsec) / 1000000000)) return -EINVAL;
    __atomic_fetch_add(&androdos_aosp_wait_calls, 1, __ATOMIC_RELEASE);
    (void)androdos_sync_wake((uint64_t)&androdos_aosp_wait_calls, 1);
    if (!deadline) {
        // AOSP propagates ETIMEDOUT even for a null deadline. Chunking is a
        // host policy, not a guest timeout: retry until wake/change/error.
        for (;;) {
            const int status = (int)androdos_sync_wait((uint64_t)address, (uint32_t)expected, 5000);
            if (status != -ETIMEDOUT) return status;
        }
    }
    if (deadline->tv_sec < 0) return -ETIMEDOUT;
    const int64_t end = deadline->tv_sec * INT64_C(1000000000) + deadline->tv_nsec;
    for (;;) {
        const int64_t now = androdos_clock_ns(realtime ? 0 : 1);
        if (now < 0) return (int)now;
        if (end <= now) return -ETIMEDOUT;
        const uint64_t remaining = (uint64_t)(end - now);
        uint64_t ms = remaining / 1000000 + ((remaining % 1000000) != 0);
        // Recheck wall-clock deadlines often so clock changes are observed.
        const uint64_t maximum = realtime ? 20 : 5000;
        if (ms > maximum) ms = maximum;
        const int status = (int)androdos_sync_wait((uint64_t)address, (uint32_t)expected, ms);
        if (status != -ETIMEDOUT) return status;
    }
}
int __futex_wake_ex(volatile void* address, bool shared, int count) {
    if (shared || (count != 1 && count != INT_MAX)) return -38;
    __atomic_fetch_add(&androdos_aosp_wake_calls, 1, __ATOMIC_RELEASE);
    return (int)androdos_sync_wake((uint64_t)address, count == INT_MAX ? 1 : 0);
}
extern "C" uint64_t androdos_aosp_rejection_test(void) {
    uint32_t word = 0;
    uint64_t result = 0;
    if (__futex_wait_ex(&word, true, 0) == -38) result |= 1;
    const timespec invalid_nsec{0, 1000000000};
    const timespec overflowing{INT64_MAX, 0};
    if (__futex_wait_ex(&word, false, 0, true, &invalid_nsec) == -EINVAL) result |= 2;
    if (__futex_wait_ex(&word, false, 0, false, &overflowing) == -EINVAL) result |= 4;
    if (__futex_wake_ex(&word, true, INT_MAX) == -38) result |= 8;
    if (__futex_wake_ex(&word, false, 2) == -38) result |= 16;
    return result;
}

int __futex_pi_lock_ex(volatile void*, bool, bool, const timespec*) { return -ENOTSUP; }
int __futex_pi_unlock(volatile void*, bool) { return -ENOTSUP; }
