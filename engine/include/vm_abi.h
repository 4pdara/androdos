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
// A6 M1/M-a: compiled fixture code loaded from an odex and run in the AppContainer
// (art/windows/java/compiled_test.cpp). Counts are exact expectations of the runner.
#define ADR_COMPILED_TEST_VERSION UINT64_C(1)
typedef struct AdrCompiledTestStats {
    uint64_t version, appcontainer, vm_created, vm_destroyed, failure_line;
    uint64_t compiled_methods;          // fixture methods whose entry is optimized code in the odex
    uint64_t reference_interpreted;     // the same methods from the key-less odex, interpreted
    uint64_t checksum_cases;            // compiled == interpreted == C++ reference
    uint64_t null_pointer_caught;       // compiled implicit null check -> caught NullPointerException
    uint64_t stack_overflow_depth;      // compiled recursion depth at the caught StackOverflowError
    uint64_t reference_overflow_depth;  // same, interpreted
    uint64_t keyless_refused;           // OatFile::Open refused the key-less odex for the thread slot
    uint64_t compiled_odex_opened;      // OatFile::Open admitted the compiled odex
    uint64_t checksum_code_bytes;       // size of the compiled checksum() body
    uint64_t protected_bytes, reserved_bytes;  // ART protected region and overflow gap
    uint64_t overflow_headroom_bytes;   // untouched stack above the protected region after the overflow
    uint64_t stack_threads, stack_committed_bytes, stack_guard_bytes;  // CommitStackForImplicitChecks totals
    uint64_t suspend_rounds;            // compiled loop rounds while another thread ran 20 collections
} AdrCompiledTestStats;
typedef int (*AdrCompiledTest)(const char*, AdrCompiledTestStats*);
