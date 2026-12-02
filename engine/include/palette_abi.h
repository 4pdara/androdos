#pragma once
#include <stdint.h>
/* Finite AndroDos test bridge. Not Android's palette ABI or a JNI ABI.
   Only the calling thread is addressable; no pointers or OS TIDs cross it. */
#define ADR_PALETTE_VERSION 1
#define ADR_PALETTE_GET_PRIORITY 1
#define ADR_PALETTE_SET_PRIORITY 2
#define ADR_PALETTE_TRACE_BEGIN 3
#define ADR_PALETTE_TRACE_END 4
#define ADR_PALETTE_TRACE_DEPTH 5
#define ADR_PALETTE_UNSUPPORTED 6
typedef struct AdrPaletteStats {
    uint64_t version, calls, priority_verified, thread_cleanups, automatic_ends;
    uint64_t begins, ends, nanos, errors, cleanup_errors;
} AdrPaletteStats;
#ifdef __cplusplus
extern "C" {
#endif
int64_t androdos_art_palette(uint64_t operation, uint64_t argument);
#ifdef __cplusplus
}
#endif
