#include <pthread.h>
#include <errno.h>
#include "resource.h"
// Selected ABI port; the Linux pthread_create/join implementations are not used.
extern "C" pthread_t pthread_self() {
    const int64_t id = androdos_thread_self();
    if (id < 0 || id == INT64_MAX) __builtin_trap();
    return (pthread_t)(id + 1);
}
extern "C" int pthread_equal(pthread_t left, pthread_t right) { return left == right; }
extern "C" int pthread_create(pthread_t* thread, const pthread_attr_t* attr, void* (*entry)(void*), void* arg) {
    if (!thread || !entry) return EINVAL;
    if (attr) return ENOTSUP; // Default joinable workers only, Windows-owned stack.
    const int64_t id = androdos_thread_create((uint64_t)entry, (uint64_t)arg);
    if (id < 0) return (int)-id;
    *thread = (pthread_t)(id + 1); return 0;
}
extern "C" int pthread_join(pthread_t thread, void** result) {
    if (thread == pthread_self()) return EDEADLK;
    if (thread <= 1) return ESRCH;
    uint64_t value = 0; int status;
    do { status = (int)androdos_thread_join((uint64_t)(thread - 1), 5000, &value); } while (status == ADR_ETIMEDOUT);
    if (status != 0) return -status;
    if (result) *result = (void*)value;
    return 0;
}
extern "C" int pthread_detach(pthread_t) { return ENOTSUP; }
