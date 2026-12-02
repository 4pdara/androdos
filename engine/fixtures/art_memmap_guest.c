#include "probe.h"
extern int64_t androdos_art_memmap_test(uint64_t);
#define CHECK(expr) do { if (!(expr)) { result->resource_failure_line = __LINE__; return 0; } } while (0)
uint64_t androdos_art_memmap_probe(const ProbeApi* api, ProbeResult* result) {
    (void)api;
#ifdef ANDRODOS_ART_MEMMAP_READONLY
    if (result->host_read == -5 && result->peer_read == -5) { androdos_art_memmap_test(1); return 0; }
#endif
#ifdef ANDRODOS_ART_MEMMAP_FREED
    if (result->host_read == -5 && result->peer_read == -5) { androdos_art_memmap_test(2); return 0; }
#endif
    CHECK(androdos_art_memmap_test(UINT64_MAX) == ADR_EINVAL);
    CHECK(androdos_art_memmap_test(0) == 0);
    CHECK(androdos_art_memmap_test(0) == ADR_EBUSY);
    result->resource_denied = 2;
    result->resource_value = 42;
    return ANDRODOS_PROBE_MAGIC;
}
