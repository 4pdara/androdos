#include "probe.h"
#include <pthread.h>
extern "C" {
extern uint32_t androdos_aosp_wait_calls;
extern uint32_t androdos_aosp_wake_calls;
uint64_t androdos_aosp_rejection_test(void);
int androdos_guard_acquire(uint64_t*);
void androdos_guard_release(uint64_t*);
void androdos_guard_abort(uint64_t*);
}
static thread_local uint64_t marker = 29;
static uint32_t guard_gate, once_gate;
static uint32_t guard_runs, once_runs, abort_runs;
static uint64_t guard_payload, once_payload, abort_payload;
static uint64_t retry_guard, serial_guard;
static pthread_once_t once_control = PTHREAD_ONCE_INIT;
static const uint32_t readonly_word = 7;
static uint32_t* const relro_word = &guard_gate;
static uint32_t load(uint32_t* value) { return __atomic_load_n(value, __ATOMIC_ACQUIRE); }
static void store(uint32_t* word, uint32_t value) { __atomic_store_n(word, value, __ATOMIC_RELEASE); }
static bool wait_for(uint32_t* word, uint32_t minimum) {
    while (load(word) < minimum) {
        uint32_t old = load(word); if (old >= minimum) break;
        const auto status = androdos_sync_wait((uint64_t)word, old, 1000);
        if (status != 0 && status != ADR_EAGAIN) return false;
    }
    return true;
}
__attribute__((noinline)) static uint64_t initialize_guarded_value() {
    __atomic_fetch_add(&guard_runs, 1, __ATOMIC_RELAXED);
#ifdef ANDRODOS_AOSP_FAULT
    __builtin_trap();
#endif
#ifdef ANDRODOS_AOSP_HANG
    for (;;) __asm__ volatile("" ::: "memory");
#endif
    if (!wait_for(&guard_gate, 1)) return 0;
    guard_payload = UINT64_C(0x616f737067756172);
    return 77123;
}
__attribute__((noinline)) static uint64_t guarded_value() {
    static uint64_t value = initialize_guarded_value();
    return value;
}
static void initialize_once() {
    __atomic_fetch_add(&once_runs, 1, __ATOMIC_RELAXED);
    if (wait_for(&once_gate, 1)) once_payload = UINT64_C(0x616f73706f6e6365);
}
struct Job { uint64_t kind, tls_ok; };
static Job jobs[3];
static uint64_t work(uint64_t argument) {
    auto* job = (Job*)argument;
    job->tls_ok = marker == 29;
    ++marker;
    uint64_t value = 0;
    if (job->kind == 0) {
        value = guarded_value();
        if (guard_payload != UINT64_C(0x616f737067756172)) return 0;
        for (unsigned i = 0; i < 1000; ++i) if (guarded_value() != value) return 0;
    } else if (job->kind == 1) {
        if (pthread_once(&once_control, initialize_once) != 0 || once_payload != UINT64_C(0x616f73706f6e6365)) return 0;
        for (unsigned i = 0; i < 1000; ++i) if (pthread_once(&once_control, initialize_once) != 0) return 0;
        value = 77124;
    } else {
        if (androdos_guard_acquire(&retry_guard)) {
            __atomic_fetch_add(&abort_runs, 1, __ATOMIC_RELAXED);
            abort_payload = UINT64_C(0x616f737061626f72);
            androdos_guard_release(&retry_guard);
        }
        if (abort_payload != UINT64_C(0x616f737061626f72)) return 0;
        value = 77125;
    }
    job->tls_ok &= marker == 30;
    return value;
}
#define CHECK(expression) do { if (!(expression)) { result->aosp_failure_line = __LINE__; return 0; } } while (0)
extern "C" uint64_t androdos_aosp_probe(const ProbeApi* api, ProbeResult* result) {
    (void)api;
    result->aosp_bridge_rejections = androdos_aosp_rejection_test();
    CHECK(result->aosp_bridge_rejections == 31);
    CHECK(androdos_sync_wait((uint64_t)&readonly_word, 7, 0) == ADR_EACCES);
    __asm__ volatile("" : : "r"(&relro_word) : "memory");
    CHECK(androdos_sync_wait((uint64_t)&relro_word, 0, 0) == ADR_EACCES);
    CHECK(androdos_sync_wait(65536, 0, 0) == ADR_EACCES);
    CHECK(androdos_sync_wait((uint64_t)&guard_gate + 1, 0, 0) == ADR_EINVAL);
    for (uint64_t phase = 0; phase < 3; ++phase) {
        store(&androdos_aosp_wait_calls, 0);
        store(&androdos_aosp_wake_calls, 0);
        if (phase == 2) CHECK(androdos_guard_acquire(&retry_guard) == 1);
        uint64_t ids[3]{};
        const uint64_t count = phase == 2 ? 2 : 3;
        for (uint64_t i = 0; i < count; ++i) {
            jobs[i].kind = phase; jobs[i].tls_ok = 0;
            const auto id = androdos_thread_create((uint64_t)&work, (uint64_t)&jobs[i]); CHECK(id > 0); ids[i] = (uint64_t)id;
        }
        CHECK(wait_for(&androdos_aosp_wait_calls, 2)); // Real upstream contention paths must be reached.
        if (phase == 0) { store(&guard_gate, 1); CHECK(androdos_sync_wake((uint64_t)&guard_gate, 1) == 0); }
        else if (phase == 1) { store(&once_gate, 1); CHECK(androdos_sync_wake((uint64_t)&once_gate, 1) == 0); }
        else androdos_guard_abort(&retry_guard);
        for (uint64_t i = 0; i < count; ++i) {
            uint64_t value = 0; CHECK(androdos_thread_join(ids[i], 1000, &value) == 0 && value == 77123 + phase);
            CHECK(jobs[i].tls_ok == 1); result->aosp_value += value;
            ++result->aosp_workers; result->aosp_tls += jobs[i].tls_ok;
        }
        CHECK(load(&androdos_aosp_wake_calls) >= 1);
    }
    CHECK(marker == 29 && guard_runs == 1 && once_runs == 1 && abort_runs == 1);
    CHECK(androdos_guard_acquire(&serial_guard) == 1);
    androdos_guard_abort(&serial_guard);
    CHECK(serial_guard == 0 && androdos_guard_acquire(&serial_guard) == 1);
    androdos_guard_release(&serial_guard);
    CHECK(androdos_guard_acquire(&serial_guard) == 0);
    const auto memory = androdos_memory_map(4096, 3); CHECK(memory > 0);
    CHECK(androdos_sync_wait((uint64_t)memory, 1, 0) == ADR_EAGAIN);
    CHECK(androdos_sync_wake((uint64_t)memory, 1) == 0);
    CHECK(androdos_memory_unmap((uint64_t)memory, 4096) == 0);
    result->aosp_guard_runs = guard_runs; result->aosp_once_runs = once_runs; result->aosp_abort_runs = abort_runs;
    return ANDRODOS_PROBE_MAGIC;
}
