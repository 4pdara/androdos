#pragma once
// libdmabufheap's BufferAllocator: on Android it allocates a buffer from a
// kernel dma-buf heap (/dev/dma_heap/system) and returns its file
// descriptor, which C2DmaBufAllocator.cpp (original) maps with mmap and
// closes with native_handle_close. The host heap (mediacodec/dmabuf_heap.cpp)
// gives the same: a descriptor of a shareable memory object of the size
// asked for, zero-filled as the kernel heap's pages are. Windows: memory of
// the process under a descriptor of the heap's own, which the host mmap
// (win32/sys/mman.h) and native_handle_close know; Linux reference:
// memfd_create.
#include <string>
#include <stddef.h>

class BufferAllocator {
public:
    BufferAllocator() = default;
    int Alloc(const std::string& heap_name, size_t len, unsigned int heap_flags = 0, size_t legacy_align = 0);
    int AllocSystem(bool cpu_access_needed, size_t len, unsigned int heap_flags = 0, size_t legacy_align = 0);
    static bool CheckIonSupport() { return false; }
};
