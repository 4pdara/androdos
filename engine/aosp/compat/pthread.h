#pragma once
#include <limits.h>
/* Build interface for the pinned pthread_once.cpp only, not a pthread header. */
/* Layout/initializer checked against the pinned upstream headers by the builder. */
typedef int pthread_once_t;
#define PTHREAD_ONCE_INIT 0
#define __predict_true(x) __builtin_expect(!!(x), 1)
#ifdef __cplusplus
extern "C" {
#endif
int pthread_once(pthread_once_t*, void (*)(void));
#ifdef __cplusplus
}
#endif
