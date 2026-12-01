#include <pthread.h>
#include <errno.h>
#include "resource.h"
extern "C" {
int androdos_upstream_mutex_init(pthread_mutex_t*, const pthread_mutexattr_t*);
int androdos_upstream_mutex_destroy(pthread_mutex_t*);
int androdos_upstream_mutex_lock(pthread_mutex_t*);
int androdos_upstream_mutex_trylock(pthread_mutex_t*);
int androdos_upstream_mutex_unlock(pthread_mutex_t*);
int androdos_upstream_mutex_timedlock(pthread_mutex_t*, const timespec*);
int androdos_upstream_mutex_timedlock_monotonic_np(pthread_mutex_t*, const timespec*);
int androdos_upstream_mutex_clocklock(pthread_mutex_t*, clockid_t, const timespec*);
int androdos_upstream_mutexattr_setpshared(pthread_mutexattr_t*, int);
int androdos_upstream_mutexattr_setprotocol(pthread_mutexattr_t*, int);
int androdos_upstream_cond_init(pthread_cond_t*, const pthread_condattr_t*);
int androdos_upstream_cond_destroy(pthread_cond_t*);
int androdos_upstream_cond_wait(pthread_cond_t*, pthread_mutex_t*);
int androdos_upstream_cond_timedwait(pthread_cond_t*, pthread_mutex_t*, const timespec*);
int androdos_upstream_cond_timedwait_monotonic_np(pthread_cond_t*, pthread_mutex_t*, const timespec*);
int androdos_upstream_cond_clockwait(pthread_cond_t*, pthread_mutex_t*, clockid_t, const timespec*);
int androdos_upstream_cond_signal(pthread_cond_t*);
int androdos_upstream_cond_broadcast(pthread_cond_t*);
int androdos_upstream_condattr_setpshared(pthread_condattr_t*, int);
}
static int mutex_check(pthread_mutex_t* mutex) {
    if (androdos_sync_storage((uint64_t)mutex, sizeof(*mutex)) != 0) return ENOTSUP;
    const auto state = __atomic_load_n((uint16_t*)mutex, __ATOMIC_RELAXED);
    if (state != 0xffff && ((state & 0x2000) || (state & 0xc000) == 0xc000)) return ENOTSUP;
    return 0;
}
static int cond_check(pthread_cond_t* cond) {
    if (androdos_sync_storage((uint64_t)cond, sizeof(*cond)) != 0) return ENOTSUP;
    return (__atomic_load_n((uint32_t*)cond, __ATOMIC_RELAXED) & 1) ? ENOTSUP : 0;
}
#define MUTEX_CHECK(m) do { const int error = mutex_check(m); if (error) return error; } while (0)
#define COND_CHECK(c) do { const int error = cond_check(c); if (error) return error; } while (0)
extern "C" {
int pthread_mutex_init(pthread_mutex_t* mutex, const pthread_mutexattr_t* attr) {
    if (androdos_sync_storage((uint64_t)mutex, sizeof(*mutex)) != 0) return ENOTSUP;
    if (attr && (*attr & 0x30)) return ENOTSUP;
    return androdos_upstream_mutex_init(mutex, attr);
}
int pthread_mutexattr_setpshared(pthread_mutexattr_t* attr, int value) {
    return value == PTHREAD_PROCESS_SHARED ? ENOTSUP : androdos_upstream_mutexattr_setpshared(attr, value);
}
int pthread_mutexattr_setprotocol(pthread_mutexattr_t* attr, int value) {
    return value == PTHREAD_PRIO_INHERIT ? ENOTSUP : androdos_upstream_mutexattr_setprotocol(attr, value);
}
int pthread_mutex_destroy(pthread_mutex_t* mutex) { MUTEX_CHECK(mutex); return androdos_upstream_mutex_destroy(mutex); }
int pthread_mutex_lock(pthread_mutex_t* mutex) { MUTEX_CHECK(mutex); return androdos_upstream_mutex_lock(mutex); }
int pthread_mutex_trylock(pthread_mutex_t* mutex) { MUTEX_CHECK(mutex); return androdos_upstream_mutex_trylock(mutex); }
int pthread_mutex_unlock(pthread_mutex_t* mutex) { MUTEX_CHECK(mutex); return androdos_upstream_mutex_unlock(mutex); }
int pthread_mutex_timedlock(pthread_mutex_t* mutex, const timespec* end) { MUTEX_CHECK(mutex); return androdos_upstream_mutex_timedlock(mutex, end); }
int pthread_mutex_timedlock_monotonic_np(pthread_mutex_t* mutex, const timespec* end) { MUTEX_CHECK(mutex); return androdos_upstream_mutex_timedlock_monotonic_np(mutex, end); }
int pthread_mutex_clocklock(pthread_mutex_t* mutex, clockid_t clock, const timespec* end) { MUTEX_CHECK(mutex); return androdos_upstream_mutex_clocklock(mutex, clock, end); }
int pthread_cond_init(pthread_cond_t* cond, const pthread_condattr_t* attr) {
    if (androdos_sync_storage((uint64_t)cond, sizeof(*cond)) != 0 || (attr && (*attr & 1))) return ENOTSUP;
    return androdos_upstream_cond_init(cond, attr);
}
int pthread_condattr_setpshared(pthread_condattr_t* attr, int value) {
    return value == PTHREAD_PROCESS_SHARED ? ENOTSUP : androdos_upstream_condattr_setpshared(attr, value);
}
int pthread_cond_destroy(pthread_cond_t* cond) { COND_CHECK(cond); return androdos_upstream_cond_destroy(cond); }
int pthread_cond_wait(pthread_cond_t* cond, pthread_mutex_t* mutex) { COND_CHECK(cond); MUTEX_CHECK(mutex); return androdos_upstream_cond_wait(cond, mutex); }
int pthread_cond_timedwait(pthread_cond_t* cond, pthread_mutex_t* mutex, const timespec* end) { COND_CHECK(cond); MUTEX_CHECK(mutex); return androdos_upstream_cond_timedwait(cond, mutex, end); }
int pthread_cond_timedwait_monotonic_np(pthread_cond_t* cond, pthread_mutex_t* mutex, const timespec* end) { COND_CHECK(cond); MUTEX_CHECK(mutex); return androdos_upstream_cond_timedwait_monotonic_np(cond, mutex, end); }
int pthread_cond_clockwait(pthread_cond_t* cond, pthread_mutex_t* mutex, clockid_t clock, const timespec* end) { COND_CHECK(cond); MUTEX_CHECK(mutex); return androdos_upstream_cond_clockwait(cond, mutex, clock, end); }
int pthread_cond_signal(pthread_cond_t* cond) { COND_CHECK(cond); return androdos_upstream_cond_signal(cond); }
int pthread_cond_broadcast(pthread_cond_t* cond) { COND_CHECK(cond); return androdos_upstream_cond_broadcast(cond); }
}
