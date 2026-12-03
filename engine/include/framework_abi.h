#pragma once
#include <stdint.h>
#define ADR_FRAMEWORK_PROBE_VERSION UINT64_C(1)
typedef struct AdrFrameworkProbeStats {
    uint64_t version, appcontainer, vm_created, activity_class_resolved, apk_class_resolved;
    uint64_t activity_constructed, lifecycle_called, ui_verified, vm_destroyed, failure_line;
} AdrFrameworkProbeStats;
typedef int (*AdrFrameworkProbe)(const char*,const char*,AdrFrameworkProbeStats*);
