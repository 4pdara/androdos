#include <pthread.h>
#include <errno.h>
#include <string.h>
#include "pthread_internal.h"
#include "private/bionic_fortify.h"
#include "resource.h"
#include "private/bionic_tls.h"
static thread_local pthread_internal_t port_thread{};
pthread_internal_t* __get_thread() {
    if (port_thread.tid == 0) {
        const int64_t id = androdos_thread_self();
        if (id < 0 || id >= 0x3fffffff) __builtin_trap();
        port_thread.tid = (int)(id + 1); // Process-private owner identity, not Linux kernel TID.
    }
    return &port_thread;
}
extern "C" int* __errno() { return &__get_thread()->error; }
extern "C" int clock_gettime(clockid_t clock, timespec* out) {
    const int64_t ns = androdos_clock_ns((uint64_t)clock);
    if (ns < 0) { errno = (int)-ns; return -1; }
    out->tv_sec = ns / INT64_C(1000000000); out->tv_nsec = ns % INT64_C(1000000000); return 0;
}
extern "C" void* memset(void* destination, int value, size_t count) {
    auto* out = static_cast<volatile unsigned char*>(destination);
    for (size_t i = 0; i < count; ++i) out[i] = (unsigned char)value;
    return destination;
}
extern "C" int android_get_application_target_sdk_version() { return 35; }
extern "C" void __fortify_fatal(const char*, ...) { __builtin_trap(); }
int androdos_trace_format(char*, size_t, const char*, ...) { __builtin_trap(); }

static thread_local bionic_tls port_keys{};
bionic_tls& __get_bionic_tls() { return port_keys; }
extern "C" void androdos_thread_fini() { pthread_key_clean_all(); }
