#pragma once
#include <stddef.h>
#define ANDRODOS_MAP_LOW4G 0x08000000
extern "C" int androdos_art_mprotect(void*, size_t, int);

// Runtime callers use the same owned-allocation ledger as original MemMap.
#include <sys/types.h>
#define ANDRODOS_MADV_DONTNEED 1
#define ANDRODOS_MADV_WILLNEED 2
#define ANDRODOS_MADV_FREE 3
extern "C" void* androdos_art_runtime_mmap(void*, size_t, int, int, int, off_t);
extern "C" int androdos_art_runtime_munmap(void*, size_t);
extern "C" int androdos_art_runtime_mprotect(void*, size_t, int);
extern "C" int androdos_art_runtime_madvise(void*, size_t, int);
