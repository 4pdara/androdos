#pragma once
// The kernel's <linux/ion.h> (Android's legacy ION allocator UAPI), which
// upstream Linux no longer ships. C2DmaBufAllocator.cpp includes it for the
// ION heap constants; no ION device exists on Windows or the Linux reference.
#include <stdint.h>
#define ION_HEAP_SYSTEM_MASK (1u << 0)
#define ION_FLAG_CACHED 1
enum ion_heap_type { ION_HEAP_TYPE_SYSTEM = 0, ION_HEAP_TYPE_SYSTEM_CONTIG, ION_HEAP_TYPE_CARVEOUT, ION_HEAP_TYPE_CHUNK, ION_HEAP_TYPE_DMA };
