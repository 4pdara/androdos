#pragma once
#include <stdint.h>
#include "resource.h"
#define ANDRODOS_PROBE_ABI 7
#define ANDRODOS_PROBE_MAGIC UINT64_C(0x4144524f444f5307)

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
    uint64_t resource_value, resource_workers, resource_denied, resource_tls;
    uint64_t resource_errors, resource_limits, resource_ctor, resource_failure_line;
    uint64_t aosp_guard_runs, aosp_once_runs, aosp_abort_runs, aosp_workers;
    uint64_t aosp_tls, aosp_bridge_rejections, aosp_value, aosp_failure_line;
    uint64_t sync_mutex_value, sync_cond_value, sync_timed_out, sync_owner_checks;
    uint64_t sync_rejections, sync_workers, sync_tls, sync_failure_line;
    uint64_t sync_timeout_min_ns, sync_timeout_max_ns;
    uint64_t thread_workers, thread_tls, thread_value, thread_rejections, key_destructors, key_rounds, key_rejections, key_capacity, thread_cleanup_verified, thread_failure_line;
} ProbeResult;
