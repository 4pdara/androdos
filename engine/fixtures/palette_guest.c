#include "probe.h"
#include "palette_abi.h"

static uint32_t ready, go;
static uint64_t worker_failure[3];
#define CALL(op, arg) androdos_art_palette(ADR_PALETTE_##op, arg)
#define CHECK(test) do { if (!(test)) { result->resource_failure_line = __LINE__; __atomic_store_n(&go, 1, __ATOMIC_RELEASE); androdos_sync_wake((uint64_t)&go, 1); return 0; } } while (0)
#define WORK(test) do { if (!(test)) { worker_failure[index] = __LINE__; return 0; } } while (0)
static uint64_t worker(uint64_t index) {
    WORK(CALL(TRACE_DEPTH, 0) == 0);
    WORK(CALL(GET_PRIORITY, 0) == 5);
    WORK(CALL(SET_PRIORITY, 1) == 0 && CALL(GET_PRIORITY, 0) == 1);
    WORK(CALL(TRACE_BEGIN, index + 1) == 0 && CALL(TRACE_BEGIN, index + 1) == 0);
    __atomic_fetch_add(&ready, 1, __ATOMIC_RELEASE);
    androdos_sync_wake((uint64_t)&ready, 1);
    while (__atomic_load_n(&go, __ATOMIC_ACQUIRE) == 0) {
        const int64_t wait = androdos_sync_wait((uint64_t)&go, 0, 5000);
        WORK(wait == 0 || wait == ADR_EAGAIN);
    }
    WORK(CALL(TRACE_DEPTH, 0) == 2 && CALL(TRACE_END, 0) == 0);
    WORK(CALL(TRACE_DEPTH, 0) == 1 && CALL(GET_PRIORITY, 0) == 1);
    // Deliberately leave one span and the lowered priority for the host's
    // RuntimeBinding cleanup, after guest destructors but before done/join.
    return 100 + index;
}
uint64_t androdos_palette_probe(const ProbeApi* api, ProbeResult* result) {
    (void)api;
    const int canonical[] = {1, 1, 3, 3, 5, 6, 6, 8, 8, 8};
    CHECK(CALL(GET_PRIORITY, 0) == 5 && CALL(TRACE_DEPTH, 0) == 0);
    CHECK(CALL(GET_PRIORITY, 1) == ADR_EINVAL);
    CHECK(CALL(SET_PRIORITY, 0) == ADR_EINVAL);
    CHECK(CALL(SET_PRIORITY, UINT64_MAX) == ADR_EINVAL);
    CHECK(CALL(TRACE_BEGIN, 0) == ADR_EINVAL && CALL(TRACE_BEGIN, 65) == ADR_EINVAL);
    CHECK(CALL(TRACE_END, 1) == ADR_EINVAL);
    CHECK(androdos_art_palette(UINT64_MAX, 0) == ADR_EINVAL);
    CHECK(CALL(UNSUPPORTED, 0) == ADR_ENOSYS);
    CHECK(CALL(TRACE_END, 0) == ADR_EINVAL);
    result->resource_denied = 9;
    for (uint64_t p = 1; p <= 10; ++p) {
        CHECK(CALL(SET_PRIORITY, p) == 0);
        CHECK(CALL(GET_PRIORITY, 0) == canonical[p - 1]);
    }
    CHECK(CALL(SET_PRIORITY, 5) == 0 && CALL(TRACE_BEGIN, 64) == 0);
    int64_t ids[3];
    for (uint64_t i = 0; i < 3; ++i) {
        ids[i] = androdos_thread_create((uint64_t)&worker, i); CHECK(ids[i] > 0);
    }
    const int64_t deadline = androdos_clock_ns(1) + INT64_C(5000000000);
    while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) != 3) {
        const uint32_t observed = __atomic_load_n(&ready, __ATOMIC_ACQUIRE);
        CHECK(androdos_clock_ns(1) < deadline);
        const int64_t wait = androdos_sync_wait((uint64_t)&ready, observed, 50);
        CHECK(wait == 0 || wait == ADR_EAGAIN || wait == ADR_ETIMEDOUT);
    }
    CHECK(CALL(TRACE_DEPTH, 0) == 1 && CALL(GET_PRIORITY, 0) == 5);
    __atomic_store_n(&go, 1, __ATOMIC_RELEASE); CHECK(androdos_sync_wake((uint64_t)&go, 1) == 0);
    result->resource_value = 730;
    for (unsigned i = 0; i < 3; ++i) {
        uint64_t value = 0;
        CHECK(androdos_thread_join((uint64_t)ids[i], 5000, &value) == 0);
        CHECK(worker_failure[i] == 0 && value == 100 + i);
        result->resource_value += value; ++result->resource_workers;
    }
    CHECK(CALL(TRACE_DEPTH, 0) == 1 && CALL(GET_PRIORITY, 0) == 5);
    CHECK(CALL(SET_PRIORITY, 1) == 0);
    // Main-thread cleanup must unwind its last span and restore kernel priority.
    return ANDRODOS_PROBE_MAGIC;
}
