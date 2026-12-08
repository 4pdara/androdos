// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// mmap/munmap (win32/sys/mman.h) for descriptors of the host dma-buf heap
// (dmabuf_heap.cpp): views of the section a descriptor owns. A view starts at
// the allocation granularity, so an offset inside a granule is mapped from
// the granule's start and the address returned points at the offset; munmap
// takes that address and unmaps the whole view, as one mmap call made it.
#include <sys/mman.h>
#include <windows.h>
#include <io.h>
#include <cerrno>
#include <cstdint>
#include <map>
#include <mutex>

namespace {
std::mutex views_lock;
std::map<uintptr_t, void*>& views() {
    static auto* table = new std::map<uintptr_t, void*>;
    return *table;
}
DWORD granularity() {
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwAllocationGranularity;
}
}  // namespace

extern "C" void* mmap(void* address, size_t length, int protection, int flags, int fd, off_t offset) {
    if (address || length == 0 || offset < 0 || !(flags & MAP_SHARED) || (protection & PROT_EXEC)) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    const intptr_t handle = _get_osfhandle(fd);
    if (handle == -1) {
        errno = EBADF;
        return MAP_FAILED;
    }
    const uint64_t start = static_cast<uint64_t>(offset) - static_cast<uint64_t>(offset) % granularity();
    const size_t delta = static_cast<size_t>(static_cast<uint64_t>(offset) - start);
    const DWORD access = (protection & PROT_WRITE) ? FILE_MAP_WRITE : (protection & PROT_READ) ? FILE_MAP_READ : FILE_MAP_READ;
    void* view = MapViewOfFile(reinterpret_cast<HANDLE>(handle), access, static_cast<DWORD>(start >> 32),
                               static_cast<DWORD>(start), length + delta);
    if (!view) {
        errno = GetLastError() == ERROR_INVALID_HANDLE ? EBADF : ENOMEM;
        return MAP_FAILED;
    }
    void* result = static_cast<uint8_t*>(view) + delta;
    std::lock_guard<std::mutex> guard(views_lock);
    views()[reinterpret_cast<uintptr_t>(result)] = view;
    return result;
}

extern "C" int munmap(void* address, size_t) {
    void* view = nullptr;
    {
        std::lock_guard<std::mutex> guard(views_lock);
        auto found = views().find(reinterpret_cast<uintptr_t>(address));
        if (found == views().end()) {
            errno = EINVAL;
            return -1;
        }
        view = found->second;
        views().erase(found);
    }
    if (!UnmapViewOfFile(view)) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}
