// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The host dma-buf heap behind the original C2DmaBufAllocator.cpp
// (BufferAllocator/BufferAllocator.h): Alloc returns the descriptor of a new
// zero-filled shareable memory object of the requested size, which the
// allocator maps with mmap and releases with native_handle_close, as with a
// kernel dma-buf. Windows: a pagefile-backed section owned by a C runtime
// descriptor (mapped by win32/mman.cpp). Linux reference: a memfd.
#include <BufferAllocator/BufferAllocator.h>
#include <cerrno>
#include <cstdint>
#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

int BufferAllocator::Alloc(const std::string& heap_name, size_t len, unsigned int heap_flags, size_t legacy_align) {
    (void)heap_flags; (void)legacy_align;
    // The heaps C2DmaBufAllocator asks for by default: the system heap,
    // cached or uncached (CPU access is coherent here either way).
    if (heap_name != "system" && heap_name != "system-uncached") return -ENOENT;
    if (len == 0) return -EINVAL;
#ifdef _WIN32
    const uint64_t size = len;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                        static_cast<DWORD>(size >> 32), static_cast<DWORD>(size), nullptr);
    if (!section) return -ENOMEM;
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(section), _O_RDWR | _O_BINARY);
    if (fd < 0) {
        CloseHandle(section);
        return -EMFILE;
    }
    return fd;
#else
    const int fd = memfd_create("androdos-dmabuf", MFD_CLOEXEC);
    if (fd < 0) return -errno;
    if (ftruncate(fd, static_cast<off_t>(len)) != 0) {
        const int error = errno;
        close(fd);
        return -error;
    }
    return fd;
#endif
}

int BufferAllocator::AllocSystem(bool cpu_access_needed, size_t len, unsigned int heap_flags, size_t legacy_align) {
    return Alloc(cpu_access_needed ? "system" : "system-uncached", len, heap_flags, legacy_align);
}
