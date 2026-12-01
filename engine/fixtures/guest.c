#include "probe.h"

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
    return ANDRODOS_PROBE_MAGIC;
}
