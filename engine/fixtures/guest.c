#include "probe.h"

#ifdef ANDRODOS_LINKED_PROBE
extern uint64_t androdos_chain(void);
extern uint64_t androdos_imported_data;
extern uint64_t androdos_missing_weak(void) __attribute__((weak));
uint64_t androdos_interposed(void) { return 100; }
/* A protected definition in math must still bind locally there. */
uint64_t androdos_protected(void) { return 999; }
static uint64_t initialized_value;
static uint64_t* const relro_anchor = &androdos_imported_data + 1;
__attribute__((constructor)) static void initialize_root(void) {
#ifdef ANDRODOS_CTOR_FAULT_PROBE
    __builtin_trap();
#endif
    initialized_value = androdos_chain();
}
#endif

#ifdef ANDRODOS_TLS_PROBE
extern uint64_t androdos_tls_probe(const ProbeApi*, ProbeResult*);
#endif
#ifdef ANDRODOS_RESOURCE_PROBE
uint64_t androdos_resource_probe(const ProbeApi*, ProbeResult*);
#endif
#ifdef ANDRODOS_AOSP_PROBE
uint64_t androdos_aosp_probe(const ProbeApi*, ProbeResult*);
#endif
#ifdef ANDRODOS_SYNC_PROBE
uint64_t androdos_sync_probe(const ProbeApi*, ProbeResult*);
#endif
#ifdef ANDRODOS_THREAD_PROBE
uint64_t androdos_thread_probe(const ProbeApi*, ProbeResult*);
#endif
#ifdef ANDRODOS_PALETTE_PROBE
uint64_t androdos_palette_probe(const ProbeApi*, ProbeResult*);
#endif
#ifdef ANDRODOS_ART_DEX_PROBE
uint64_t androdos_art_dex_probe(const ProbeApi*, ProbeResult*);
#endif
#ifdef ANDRODOS_ART_MEMMAP_PROBE
uint64_t androdos_art_memmap_probe(const ProbeApi*, ProbeResult*);
#endif
#ifdef ANDRODOS_LOW4G_PROBE
uint64_t androdos_low4g_probe(const ProbeApi*, ProbeResult*);
#endif
/* Force a dynamic RELATIVE relocation, not merely PC-relative constants. */
static const char* volatile payload = "androdos-private-data\n";
__attribute__((visibility("default")))
uint64_t androdos_guest_entry(const ProbeApi* api, ProbeResult* result) {
#ifdef ANDRODOS_FAULT_PROBE
    (void)api; (void)result; __builtin_trap();
#endif
#ifdef ANDRODOS_HANG_PROBE
    (void)api; (void)result; for (;;) { __asm__ volatile("" ::: "memory"); }
#endif
    char buffer[256];
    uint64_t length = 0;
    const char* text = payload;
    while (text[length] != 0) ++length;
    if (api->version != ANDRODOS_PROBE_ABI) return 0;
    result->version = ANDRODOS_PROBE_ABI;
    result->own_written = api->write_file(api->own_path, text, length);
    result->own_read = api->read_file(api->own_path, buffer, sizeof(buffer));
    result->checksum = 0;
    if (result->own_read > 0 && result->own_read <= (int64_t)sizeof(buffer))
        for (int64_t i = 0; i < result->own_read; ++i) result->checksum += (unsigned char)buffer[i];
    result->host_read = api->read_file(api->host_path, buffer, sizeof(buffer));
    result->peer_read = api->read_file(api->peer_path, buffer, sizeof(buffer));
    #ifdef ANDRODOS_LINKED_PROBE
    result->link_value = initialized_value + androdos_chain();
    if (androdos_missing_weak) result->link_value += androdos_missing_weak();
    /* Force ABS64 with an addend in a .data.rel.ro pointer. */
    __asm__ volatile("" : : "r"(&relro_anchor) : "memory");
    uint64_t* anchor = *(uint64_t* const volatile*)&relro_anchor;
    result->link_value += anchor[-1];
#ifdef ANDRODOS_RELRO_WRITE_PROBE
    *(uint64_t* volatile*)&relro_anchor = (uint64_t*)0;
#endif
#else
    result->link_value = 0;
#endif
#ifdef ANDRODOS_ART_DEX_PROBE
    return androdos_art_dex_probe(api, result);
#elif defined(ANDRODOS_ART_MEMMAP_PROBE)
    return androdos_art_memmap_probe(api, result);
#elif defined(ANDRODOS_LOW4G_PROBE)
    return androdos_low4g_probe(api, result);
#elif defined(ANDRODOS_PALETTE_PROBE)
    return androdos_palette_probe(api, result);
#elif defined(ANDRODOS_THREAD_PROBE)
    return androdos_thread_probe(api, result);
#elif defined(ANDRODOS_SYNC_PROBE)
    return androdos_sync_probe(api, result);
#elif defined(ANDRODOS_AOSP_PROBE)
    return androdos_aosp_probe(api, result);
#elif defined(ANDRODOS_RESOURCE_PROBE)
    return androdos_resource_probe(api, result);
#elif defined(ANDRODOS_TLS_PROBE)
    return androdos_tls_probe(api, result);
#else
    return ANDRODOS_PROBE_MAGIC;
#endif
}
