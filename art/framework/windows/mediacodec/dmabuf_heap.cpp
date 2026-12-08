// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The host dma-buf heap behind the original C2DmaBufAllocator.cpp
// (BufferAllocator/BufferAllocator.h): Alloc returns the descriptor of a new
// zero-filled shareable memory object of the requested size, which the
// allocator maps with mmap and releases with native_handle_close, as with a
// kernel dma-buf. Windows: a temporary file of the process's TEMP directory
// (the app's own under the AppContainer), deleted when its last handle
// closes, owned by a C runtime descriptor and mapped by win32/mman.cpp. A
// pagefile-backed section cannot be the descriptor: the C runtime's
// _open_osfhandle refuses handles that are not files, pipes or devices (it
// worked under Wine only; Windows answered every allocation with an error,
// run 48121057079). Marked temporary, its pages stay in the cache.
// Linux reference: a memfd.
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
    wchar_t directory[MAX_PATH + 1];
    wchar_t path[MAX_PATH + 1];
    const DWORD length = GetTempPathW(MAX_PATH + 1, directory);
    if (length == 0 || length > MAX_PATH || !GetTempFileNameW(directory, L"c2b", 0, path)) return -EACCES;
    HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        DeleteFileW(path);
        return -EACCES;
    }
    LARGE_INTEGER size;
    size.QuadPart = static_cast<LONGLONG>(len);
    if (!SetFilePointerEx(file, size, nullptr, FILE_BEGIN) || !SetEndOfFile(file)) {
        CloseHandle(file);
        return -ENOMEM;
    }
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(file), _O_RDWR | _O_BINARY);
    if (fd < 0) {
        CloseHandle(file);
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
