#pragma once
// <sys/mman.h> for the descriptors of the host dma-buf heap
// (BufferAllocator/BufferAllocator.h): a descriptor owns a Windows section
// object, and mmap maps a view of it (MapViewOfFile), at an offset rounded
// down to the allocation granularity; munmap unmaps it. Only descriptors of
// sections are mappable (mediacodec/windows/mman.cpp); others fail with EBADF.
#include <stddef.h>
#include <sys/types.h>
#define PROT_NONE 0x0
#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define PROT_EXEC 0x4
#define MAP_SHARED 0x01
#define MAP_PRIVATE 0x02
#define MAP_FAILED ((void*)-1)
#ifdef __cplusplus
extern "C" {
#endif
void* mmap(void* address, size_t length, int protection, int flags, int fd, off_t offset);
int munmap(void* address, size_t length);
#ifdef __cplusplus
}
#endif
