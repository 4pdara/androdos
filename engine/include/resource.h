#pragma once
#include <stdint.h>
/* AndroDos experimental resource ABI, not Linux syscalls or pthread ABI. */
#define ADR_READ 1
#define ADR_WRITE 2
#define ADR_EXEC 4
#define ADR_ENOENT (-2)
#define ADR_ESRCH (-3)
#define ADR_EIO (-5)
#define ADR_EAGAIN (-11)
#define ADR_ENOMEM (-12)
#define ADR_EACCES (-13)
#define ADR_EFAULT (-14)
#define ADR_EBUSY (-16)
#define ADR_EINVAL (-22)
#define ADR_EDEADLK (-35)
#define ADR_ENOSYS (-38)
#define ADR_ETIMEDOUT (-110)
#ifdef __cplusplus
extern "C" {
#endif
int64_t androdos_memory_map(uint64_t size, uint64_t protection);
/* Entire anonymous allocation below 4 GiB; never falls back to a high address. */
int64_t androdos_memory_map_low4g(uint64_t size, uint64_t protection);
int64_t androdos_memory_protect(uint64_t address, uint64_t size, uint64_t protection);
int64_t androdos_memory_unmap(uint64_t address, uint64_t size);
int64_t androdos_thread_create(uint64_t entry, uint64_t argument);
int64_t androdos_thread_join(uint64_t id, uint64_t timeout_ms, uint64_t* result);
int64_t androdos_thread_self(void);
int64_t androdos_wait(uint64_t address, uint64_t expected, uint64_t timeout_ms);
int64_t androdos_wake(uint64_t address, uint64_t all);
/* Private-process synchronization also accepts writable, non-RELRO ELF data. */
int64_t androdos_sync_wait(uint64_t address, uint64_t expected, uint64_t timeout_ms);
int64_t androdos_sync_wake(uint64_t address, uint64_t all);
int64_t androdos_sync_storage(uint64_t address, uint64_t size);
int64_t androdos_clock_ns(uint64_t clock_id);
#ifdef __cplusplus
}
#endif
typedef struct GuestResourceStats {
    uint64_t maps_created, protect_calls, explicit_unmaps, automatic_unmaps;
    uint64_t peak_bytes, live_maps, live_bytes;
    uint64_t threads_created, threads_joined, automatic_joins, peak_threads, live_threads;
    uint64_t waits, wakes;
    uint64_t low4g_maps_created, low4g_highest_end;
} GuestResourceStats;
