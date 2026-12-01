#pragma once
#include <stdint.h>
#define ANDRODOS_PROBE_ABI 3
#define ANDRODOS_PROBE_MAGIC UINT64_C(0x4144524f444f5303)

/* Test ABI only. This is not an Android syscall or JNI ABI. */
typedef int64_t (*ProbeRead)(const char*, char*, uint64_t);
typedef int64_t (*ProbeWrite)(const char*, const char*, uint64_t);
typedef struct ProbeApi {
    uint64_t version;
    ProbeRead read_file;
    ProbeWrite write_file;
    const char* own_path;
    const char* host_path;
    const char* peer_path;
} ProbeApi;
typedef struct ProbeResult {
    uint64_t version;
    int64_t own_written;
    int64_t own_read;
    int64_t host_read;
    int64_t peer_read;
    uint64_t checksum;
    uint64_t link_value;
    uint64_t tls_initial, tls_final, tls_zero, tls_address, tls_import_address, tls_canary;
} ProbeResult;
