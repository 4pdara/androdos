// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// mmap/munmap (win32/sys/mman.h): the descriptors of the host dma-buf heap
// are the heap's own (dmabuf_heap.cpp); those of the files MediaMuxer's WebM
// writer maps (milestone 3) give views of a section over the file (the view
// keeps the section alive after its handle is closed). Such a view starts at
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

// The heap's part (dmabuf_heap.cpp).
bool AndroDosMediaHeapMap(int fd, size_t length, long long offset, void** address);
bool AndroDosMediaHeapUnmap(void* address);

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

namespace {
void* map_view(void* address, size_t length, int protection, int flags, int fd, long long offset) {
    if (address || length == 0 || offset < 0 || !(flags & MAP_SHARED) || (protection & PROT_EXEC)) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    void* shared = nullptr;
    if (AndroDosMediaHeapMap(fd, length, offset, &shared)) return shared ? shared : MAP_FAILED;
    const intptr_t handle = _get_osfhandle(fd);
    if (handle == -1) {
        errno = EBADF;
        return MAP_FAILED;
    }
    const uint64_t start = static_cast<uint64_t>(offset) - static_cast<uint64_t>(offset) % granularity();
    const size_t delta = static_cast<size_t>(static_cast<uint64_t>(offset) - start);
    const bool write = (protection & PROT_WRITE) != 0;
    HANDLE section = CreateFileMappingW(reinterpret_cast<HANDLE>(handle), nullptr, write ? PAGE_READWRITE : PAGE_READONLY, 0, 0, nullptr);
    if (!section) {
        errno = GetLastError() == ERROR_INVALID_HANDLE ? EBADF : EACCES;
        return MAP_FAILED;
    }
    void* view = MapViewOfFile(section, write ? FILE_MAP_WRITE : FILE_MAP_READ, static_cast<DWORD>(start >> 32),
                               static_cast<DWORD>(start), length + delta);
    CloseHandle(section);
    if (!view) {
        errno = GetLastError() == ERROR_INVALID_HANDLE ? EBADF : ENOMEM;
        return MAP_FAILED;
    }
    void* result = static_cast<uint8_t*>(view) + delta;
    std::lock_guard<std::mutex> guard(views_lock);
    views()[reinterpret_cast<uintptr_t>(result)] = view;
    return result;
}
}  // namespace

extern "C" void* mmap(void* address, size_t length, int protection, int flags, int fd, off_t offset) {
    return map_view(address, length, protection, flags, fd, offset);
}

extern "C" void* mmap64(void* address, size_t length, int protection, int flags, int fd, long long offset) {
    return map_view(address, length, protection, flags, fd, offset);
}

// msync: the view's dirty pages written to the file (MS_SYNC: and to disk).
extern "C" int msync(void* address, size_t length, int flags) {
    if (!FlushViewOfFile(address, length)) {
        errno = EINVAL;
        return -1;
    }
    (void)flags;
    return 0;
}

extern "C" int munmap(void* address, size_t) {
    if (AndroDosMediaHeapUnmap(address)) return 0;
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
