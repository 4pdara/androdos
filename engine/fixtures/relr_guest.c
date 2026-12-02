#include "probe.h"

// 130 writable pointer slots force multiple consecutive RELR bitmaps.
// Volatile loads prevent the compiler from replacing the relocated pointers.
static const char text[] = "androdos-private-data\n";
#define P text, text, text, text, text, text, text, text
static const char* volatile pointers[] = {P, P, P, P, P, P, P, P, P, P, P, P, P, P, P, P, text, text};
#undef P

__attribute__((visibility("default")))
uint64_t androdos_guest_entry(const ProbeApi* api, ProbeResult* result) {
    if (api->version != ANDRODOS_PROBE_ABI) return 0;
    for (unsigned i = 0; i < sizeof(pointers) / sizeof(pointers[0]); ++i)
        if (pointers[i] != text || pointers[i][0] != 'a' || pointers[i][sizeof(text) - 2] != '\n') return 0;
    const char* payload = pointers[129];
    char buffer[256];
    result->version = ANDRODOS_PROBE_ABI;
    result->own_written = api->write_file(api->own_path, payload, sizeof(text) - 1);
    result->own_read = api->read_file(api->own_path, buffer, sizeof(buffer));
    result->checksum = 0;
    if (result->own_read > 0 && result->own_read <= (int64_t)sizeof(buffer))
        for (int64_t i = 0; i < result->own_read; ++i) result->checksum += (unsigned char)buffer[i];
    result->host_read = api->read_file(api->host_path, buffer, sizeof(buffer));
    result->peer_read = api->read_file(api->peer_path, buffer, sizeof(buffer));
    return ANDRODOS_PROBE_MAGIC;
}
