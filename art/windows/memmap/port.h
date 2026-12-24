#pragma once
#include <stddef.h>
#define ANDRODOS_MAP_LOW4G 0x08000000
// Ledger quotas for native mappings owned by the Windows MemMap backend. They
// bound bookkeeping and reserved address space; committed memory is bounded by
// the engine's Windows Job Object (per-process limit). An Activity launch needs
// several hundred ART arenas and mapped jars, far above the component probes.
// A6 M-b: 1 GiB for an app's heap (two -Xmx384m semispaces and the other spaces)
// plus 256 MiB for the boot image reservation (images, oat files and vdex; it
// must end below 0x7ffe0000, so it cannot exceed about 239 MiB).
// A6 M-c: 128 MiB more for the JIT compiler's arenas (its code cache is a
// section of its own, outside this ledger).
#define ANDRODOS_MEMMAP_MAX_REGIONS 4096
#define ANDRODOS_MEMMAP_BUDGET_BYTES (1408ull * 1024 * 1024)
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
// The Java heap's two spaces (gc/space/bump_pointer_space.cc) only reserve their addresses and take memory from Windows as
// objects need it: with all of it committed at once, every app took 768 MB of the PC's commit limit. on_demand: a whole
// anonymous mapping nothing was written to yet; then backed() before memory of it is used, and MADV_DONTNEED gives it back.
// Protections set meanwhile are kept for the pages that come later. 0 on success.
extern "C" int androdos_art_on_demand(void*, size_t);
extern "C" int androdos_art_backed(void*, size_t);
