#include "probe.h"
extern int64_t androdos_art_dex_test(uint64_t);
#define CHECK(expr) do { if (!(expr)) { result->resource_failure_line = __LINE__; return 0; } } while (0)
uint64_t androdos_art_dex_probe(const ProbeApi* api, ProbeResult* result) {
    (void)api;
    CHECK(androdos_art_dex_test(UINT64_MAX) == ADR_EINVAL);
    CHECK(androdos_art_dex_test(0) == 0);
    CHECK(androdos_art_dex_test(0) == ADR_EBUSY);
    result->resource_denied = 2;
    result->resource_value = 42;
    return ANDRODOS_PROBE_MAGIC;
}
