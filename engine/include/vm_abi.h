#pragma once
#include <stdint.h>
#define ADR_VM_TEST_VERSION UINT64_C(1)
typedef struct AdrVmTestStats {
    uint64_t version, appcontainer, vm_created, java_executed;
    uint64_t answer, add_cases, array_hash_checked, java_exception_checked;
    uint64_t non_instantiable_cases, allocated_bytes, gc_requested, vm_destroyed;
    uint64_t failure_line;
} AdrVmTestStats;
typedef int (*AdrVmRunTest)(const char*, const char*, AdrVmTestStats*);
