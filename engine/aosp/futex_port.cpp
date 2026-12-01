#include "private/bionic_futex.h"
#include "resource.h"
extern "C" {
uint32_t androdos_aosp_wait_calls = 0;
uint32_t androdos_aosp_wake_calls = 0;
}
int __futex_wait_ex(volatile void* address, bool shared, int expected, bool realtime, const timespec* deadline) {
    if (shared || realtime || deadline) return -38;
    __atomic_fetch_add(&androdos_aosp_wait_calls, 1, __ATOMIC_RELEASE);
    (void)androdos_sync_wake((uint64_t)&androdos_aosp_wait_calls, 1);
    return (int)androdos_sync_wait((uint64_t)address, (uint32_t)expected, 5000);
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
    if (__futex_wait_ex(&word, false, 0, true, nullptr) == -38) result |= 2;
    if (__futex_wait_ex(&word, false, 0, false, reinterpret_cast<const timespec*>(1)) == -38) result |= 4;
    if (__futex_wake_ex(&word, true, INT_MAX) == -38) result |= 8;
    if (__futex_wake_ex(&word, false, 2) == -38) result |= 16;
    return result;
}
