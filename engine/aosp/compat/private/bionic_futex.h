#pragma once
#include <limits.h>
#include <stdint.h>
struct timespec;
/* Port seam replacing Linux futex internals. This is not the upstream header.
 * Only private, untimed waits and wake-one/wake-all are implemented. */
__attribute__((visibility("hidden"))) int __futex_wait_ex(volatile void*, bool, int, bool = false, const timespec* = nullptr);
__attribute__((visibility("hidden"))) int __futex_wake_ex(volatile void*, bool, int);
