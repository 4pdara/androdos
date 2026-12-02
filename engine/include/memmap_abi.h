#pragma once
#include <stdint.h>
#define ADR_MEMMAP_VERSION 1
typedef struct AdrMemMapStats {
    uint64_t version, passed, checks, anonymous_maps, file_maps;
    uint64_t releases, live_regions, live_pages, low_highest_end;
    uint64_t reservation_splits, protects, worker_rounds;
} AdrMemMapStats;
