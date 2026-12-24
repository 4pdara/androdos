/* SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 AndroDos contributors
 *
 * The first use of a lock that was only declared (PTHREAD_RWLOCK_INITIALIZER) by two threads at once.
 *
 * MinGW-w64's winpthreads (11.0.1, rwlock.c) makes such a lock at its first use. A thread that comes
 * while another one makes it gets EINVAL from rwlock_static_init, and with it from pthread_rwlock_rdlock
 * or wrlock, instead of the lock. BoringSSL calls abort() then: an app whose first secure connections
 * began together ended without a word (exit 3). Others went on without the lock.
 *
 * Every module here has its own winpthreads inside, so each links this file with --wrap for the six
 * functions below (scripts/thread_locks.py). The lock is made whole beside, and put in its place once.
 */
#include <errno.h>
#include <pthread.h>
#include <windows.h>

static int made(pthread_rwlock_t* lock) {
    pthread_rwlock_t own;
    int result;
    if (!lock) return EINVAL;
    if (__atomic_load_n(lock, __ATOMIC_ACQUIRE) != PTHREAD_RWLOCK_INITIALIZER) return 0;
    result = pthread_rwlock_init(&own, NULL);
    if (result) return result;
    if (InterlockedCompareExchangePointer((PVOID volatile*)lock, (PVOID)own, (PVOID)PTHREAD_RWLOCK_INITIALIZER) !=
        (PVOID)PTHREAD_RWLOCK_INITIALIZER)
        pthread_rwlock_destroy(&own); /* another thread's lock is there */
    return 0;
}

#define FIRST_MADE(name, parameters, arguments)                        \
    int __real_pthread_rwlock_##name parameters;                       \
    int __wrap_pthread_rwlock_##name parameters;                       \
    int __wrap_pthread_rwlock_##name parameters {                      \
        const int result = made(lock);                                 \
        return result ? result : __real_pthread_rwlock_##name arguments; \
    }
FIRST_MADE(rdlock, (pthread_rwlock_t * lock), (lock))
FIRST_MADE(wrlock, (pthread_rwlock_t * lock), (lock))
FIRST_MADE(tryrdlock, (pthread_rwlock_t * lock), (lock))
FIRST_MADE(trywrlock, (pthread_rwlock_t * lock), (lock))
FIRST_MADE(timedrdlock, (pthread_rwlock_t * lock, const struct timespec* until), (lock, until))
FIRST_MADE(timedwrlock, (pthread_rwlock_t * lock, const struct timespec* until), (lock, until))
