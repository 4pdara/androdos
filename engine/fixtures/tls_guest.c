#include "probe.h"
extern _Thread_local uint64_t androdos_tls_counter;
extern _Thread_local uint64_t androdos_tls_zero;
extern uint64_t androdos_tls_tick(void);
static _Thread_local uint64_t root_counter __attribute__((aligned(64))) = 11;
static _Thread_local uint64_t root_zero;
#if defined(__aarch64__)
extern uint64_t androdos_tls_abi_canary(void);
#endif
__attribute__((constructor)) static void initialize_root_tls(void) { root_counter += 3; }
uint64_t androdos_tls_snapshot(const ProbeApi* api, ProbeResult* result) {
    (void)api; (void)result;
    return root_counter * 100000 + androdos_tls_counter;
}
uint64_t androdos_tls_probe(const ProbeApi* api, ProbeResult* result) {
    (void)api;
#if defined(ANDRODOS_TLS_BAD_MODULE) || defined(ANDRODOS_TLS_BAD_OFFSET)
    extern void* __tls_get_addr(const uint64_t*);
    const uint64_t invalid[] = {
#ifdef ANDRODOS_TLS_BAD_MODULE
        0, 0
#else
        1, UINT64_MAX
#endif
    };
    (void)__tls_get_addr(invalid);
    return 0;
#endif
    result->tls_initial = root_counter * 1000 + androdos_tls_counter;
    result->tls_zero = root_zero + androdos_tls_zero;
    result->tls_address = (uint64_t)&root_counter;
    result->tls_import_address = (uint64_t)&androdos_tls_counter;
    result->tls_canary = 1;
#if defined(__aarch64__)
    result->tls_canary = androdos_tls_abi_canary();
#endif
    if ((result->tls_address & 63) || (result->tls_import_address & 63) || !result->tls_canary) return 0;
    for (uint64_t i = 0; i < 10000; ++i) {
        ++root_counter; ++root_zero;
        if (androdos_tls_tick() != androdos_tls_counter) return 0;
        if (root_zero != i + 1 || androdos_tls_zero != i + 1) return 0;
    }
    result->tls_final = androdos_tls_snapshot(0, 0);
    return ANDRODOS_PROBE_MAGIC;
}
