#pragma once
#include <stdint.h>
#define ADR_DEX_VERSION 1
// Fixed diagnostic C ABI. No C++ objects, guest pointers or filenames cross it.
typedef struct AdrDexStats {
    uint64_t version, passed, checks, positive_cases, negative_cases;
    uint64_t dex_files, classes, methods, answer_bytecode_verified;
    uint64_t repeat_rounds, file_maps, live_regions, live_pages, failure_line;
} AdrDexStats;
