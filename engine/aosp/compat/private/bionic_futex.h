#pragma once
#include <limits.h>
#include <stdint.h>
#include <time.h>
#define FUTEX_WAITERS 0x80000000
#define FUTEX_OWNER_DIED 0x40000000
#define FUTEX_TID_MASK 0x3fffffff
/* Port seam replacing Linux futex internals. This is not the upstream header.
 * Private waits with realtime/monotonic deadlines and wake-one/all are implemented. */
__attribute__((visibility("hidden"))) int __futex_wait_ex(volatile void*, bool, int, bool = false, const timespec* = nullptr);
__attribute__((visibility("hidden"))) int __futex_wake_ex(volatile void*, bool, int);

__attribute__((visibility("hidden"))) int __futex_pi_lock_ex(volatile void*, bool, bool, const timespec*);
__attribute__((visibility("hidden"))) int __futex_pi_unlock(volatile void*, bool);
