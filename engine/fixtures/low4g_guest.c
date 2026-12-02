#include "probe.h"

static uint32_t ready, go;
static uint64_t failures[3];
#define WORK_CHECK(expr) do { if (!(expr)) { failures[index] = __LINE__; return 0; } } while (0)
static uint64_t worker(uint64_t index) {
    for (uint64_t round = 0; round < 64; ++round) {
        const int64_t page = androdos_memory_map_low4g(8192, ADR_READ | ADR_WRITE);
        WORK_CHECK(page >= 0x10000 && (uint64_t)page + 8192 < UINT64_C(0x100000000));
        /* Exercise a real pointer compressed to 32 bits and expanded again. */
        const uint32_t compressed = (uint32_t)page;
        volatile uint64_t* words = (volatile uint64_t*)(uint64_t)compressed;
        WORK_CHECK(words[0] == 0 && words[1023] == 0);
        words[0] = index + round + 1; words[1023] = 1234;
        WORK_CHECK(androdos_memory_protect((uint64_t)page + 4096, 4096, ADR_READ) == 0 && words[1023] == 1234);
        WORK_CHECK(androdos_memory_unmap((uint64_t)page, 8192) == 0);
    }
    __atomic_fetch_add(&ready, 1, __ATOMIC_RELEASE);
    WORK_CHECK(androdos_sync_wake((uint64_t)&ready, 1) == 0);
    while (!__atomic_load_n(&go, __ATOMIC_ACQUIRE)) {
        const int64_t status = androdos_sync_wait((uint64_t)&go, 0, 50);
        WORK_CHECK(status == 0 || status == ADR_EAGAIN || status == ADR_ETIMEDOUT);
    }
    return index + 1;
}
#define CHECK(expr) do { if (!(expr)) { result->resource_failure_line = __LINE__; return 0; } } while (0)
uint64_t androdos_low4g_probe(const ProbeApi* api, ProbeResult* result) {
    (void)api;
#if defined(ANDRODOS_LOW4G_READONLY) || defined(ANDRODOS_LOW4G_FREED)
    /* Let the unrestricted positive control finish; fault in the isolated
       child, after the existing host/peer-file denial has been observed. */
    if (result->host_read == -5 && result->peer_read == -5) {
        const int64_t fault_page = androdos_memory_map_low4g(4096, 3);
        CHECK(fault_page > 0);
#ifdef ANDRODOS_LOW4G_READONLY
        CHECK(androdos_memory_protect((uint64_t)fault_page, 4096, ADR_READ) == 0);
#else
        CHECK(androdos_memory_unmap((uint64_t)fault_page, 4096) == 0);
#endif
        *(volatile uint64_t*)fault_page = 42;
        return 0;
    }
#endif
    CHECK(androdos_memory_map_low4g(0, 3) == ADR_EINVAL);
    CHECK(androdos_memory_map_low4g(4097, 3) == ADR_EINVAL);
    CHECK(androdos_memory_map_low4g(UINT64_MAX, 3) == ADR_EINVAL);
    CHECK(androdos_memory_map_low4g(4096, 7) == ADR_EACCES);
    CHECK(androdos_memory_map_low4g(4096, 8) == ADR_EINVAL);
    result->resource_denied = 5;
    int64_t ids[3];
    for (uint64_t i = 0; i < 3; ++i) { ids[i] = androdos_thread_create((uint64_t)&worker, i); CHECK(ids[i] > 0); }
    const int64_t deadline = androdos_clock_ns(1) + INT64_C(5000000000);
    while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) != 3) {
        const uint32_t observed = __atomic_load_n(&ready, __ATOMIC_ACQUIRE);
        CHECK(androdos_clock_ns(1) < deadline);
        const int64_t status = androdos_sync_wait((uint64_t)&ready, observed, 50);
        CHECK(status == 0 || status == ADR_EAGAIN || status == ADR_ETIMEDOUT);
    }
    __atomic_store_n(&go, 1, __ATOMIC_RELEASE);
    CHECK(androdos_sync_wake((uint64_t)&go, 1) == 0);
    for (unsigned i = 0; i < 3; ++i) {
        uint64_t value = 0;
        CHECK(androdos_thread_join((uint64_t)ids[i], 5000, &value) == 0 && value == i + 1 && failures[i] == 0);
        result->resource_value += value; ++result->resource_workers;
    }
    /* Mixed allocations share the existing region budget and cleanup path. */
    for (unsigned i = 0; i < 16; ++i) {
        CHECK((i & 1 ? androdos_memory_map(4096, 3) : androdos_memory_map_low4g(4096, 3)) > 0);
    }
    CHECK(androdos_memory_map_low4g(4096, 3) == ADR_ENOMEM && androdos_memory_map(4096, 3) == ADR_ENOMEM);
    result->resource_limits = 2;
    return ANDRODOS_PROBE_MAGIC;
}
