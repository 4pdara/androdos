#pragma once
#include <stdint.h>
#define ADR_FRAMEWORK_PROBE_VERSION UINT64_C(3)
typedef struct AdrFrameworkProbeStats {
    uint64_t version, appcontainer, vm_created, activity_class_resolved, apk_class_resolved;
    uint64_t activity_constructed, lifecycle_called, ui_verified, vm_destroyed, failure_line;
    /* run-app: non-daemon threads still running after the app closed and
       the Framework's own threads were quit. The process then ends as
       Android ends a finished app's process (killed, not waited for) and
       vm_destroyed stays 0. The fixture's runs require 0 here, so a thread
       the host leaks still fails them. */
    uint64_t threads_left;
    /* A5 milestone 2 (ANDRODOS_GPU): HWUI's RenderThread and its worker
       pool ran. They never end (on Android the RenderThread's destructor
       aborts, and an app's process is killed, not exited), so the process
       ends right after its report, as for threads_left. */
    uint64_t renderer_threads;
} AdrFrameworkProbeStats;
typedef int (*AdrFrameworkProbe)(const char*,const char*,AdrFrameworkProbeStats*);
