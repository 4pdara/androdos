// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// POSIX functions that bionic provides and the Windows C runtime does not,
// as the media units use them (declared in androdos_media_prelude.h).
#include <cctype>
#include <cstdint>
#include <fcntl.h>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <sys/stat.h>
#include <sys/types.h>

extern "C" char* strcasestr(const char* haystack, const char* needle) {
    const size_t length = std::strlen(needle);
    if (length == 0) return const_cast<char*>(haystack);
    for (; *haystack; ++haystack) {
        size_t i = 0;
        while (i < length && haystack[i] &&
               std::tolower(static_cast<unsigned char>(haystack[i])) == std::tolower(static_cast<unsigned char>(needle[i]))) ++i;
        if (i == length) return const_cast<char*>(haystack);
    }
    return nullptr;
}

extern "C" void* memrchr(const void* buffer, int c, size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(buffer);
    while (size--) {
        if (bytes[size] == static_cast<unsigned char>(c)) return const_cast<unsigned char*>(bytes + size);
    }
    return nullptr;
}

extern "C" void* memmem(const void* haystack, size_t haystack_size, const void* needle, size_t needle_size) {
    const auto* bytes = static_cast<const unsigned char*>(haystack);
    if (needle_size == 0) return const_cast<unsigned char*>(bytes);
    for (size_t i = 0; i + needle_size <= haystack_size; ++i) {
        if (!std::memcmp(bytes + i, needle, needle_size)) return const_cast<unsigned char*>(bytes + i);
    }
    return nullptr;
}

extern "C" size_t strlcpy(char* destination, const char* source, size_t size) {
    const size_t length = std::strlen(source);
    if (size) {
        const size_t copied = length < size - 1 ? length : size - 1;
        std::memcpy(destination, source, copied);
        destination[copied] = '\0';
    }
    return length;
}

extern "C" int getloadavg(double*, int) { return -1; }

// Windows paths have no symbolic links the media units look for
// (FoundationUtils reads /proc/self/fd links for diagnostics only).
extern "C" int lstat(const char* path, struct stat* out) { return stat(path, out); }

extern "C" ssize_t readlink(const char*, char*, size_t) {
    errno = EINVAL;
    return -1;
}

// The CPU count the video decoders size their thread pools by
// (sysconf(_SC_NPROCESSORS_ONLN) in C2SoftAvcDec, C2SoftVpxDec and
// C2SoftGav1Dec); the page size. Other names are not served (-1, EINVAL).
extern "C" __declspec(dllimport) unsigned long __stdcall GetActiveProcessorCount(unsigned short group);
extern "C" long sysconf(int name) {
    switch (name) {
        case 84:   // _SC_NPROCESSORS_ONLN (androdos_media_prelude.h)
        case 83: { // _SC_NPROCESSORS_CONF
            const unsigned long count = GetActiveProcessorCount(0xffff /* ALL_PROCESSOR_GROUPS */);
            return count ? static_cast<long>(count) : 1;
        }
        case 30:   // _SC_PAGESIZE
            return 4096;
        default:
            errno = EINVAL;
            return -1;
    }
}

// fcntl(F_GETFL) for C runtime descriptors: MediaMuxer and its writers check
// that the descriptor they are given was opened for writing. The access mode
// is the one granted to the descriptor's Windows handle (ntdll's
// NtQueryObject, ObjectBasicInformation). Other commands are not served.
namespace {
struct ObjectBasicInformation {
    unsigned long attributes, grantedAccess, handleCount, pointerCount, reserved[10];
};
using NtQueryObjectFunction = long(__stdcall*)(void*, int, void*, unsigned long, unsigned long*);
}  // namespace
extern "C" __declspec(dllimport) void* __stdcall GetModuleHandleW(const wchar_t*);
extern "C" __declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
extern "C" intptr_t _get_osfhandle(int);

// 0 (read only), 1 (write only) or 2 (read and write), or -1.
extern "C" int AndroDosMediaHandleAccess(void* handle) {
    static const auto query = reinterpret_cast<NtQueryObjectFunction>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryObject"));
    ObjectBasicInformation info{};
    if (!query || !handle || query(handle, 0 /* ObjectBasicInformation */, &info, sizeof(info), nullptr) < 0) return -1;
    constexpr unsigned long kRead = 0x0001, kWrite = 0x0002 | 0x0004;   // FILE_READ_DATA; FILE_WRITE_DATA | FILE_APPEND_DATA
    const bool read = info.grantedAccess & kRead, write = info.grantedAccess & kWrite;
    return write ? (read ? 2 : 1) : 0;
}

extern "C" int fcntl(int fd, int command, ...) {
    if (command != 3 /* F_GETFL */) {
        errno = EINVAL;
        return -1;
    }
    const intptr_t handle = _get_osfhandle(fd);
    const int mode = handle == -1 ? -1 : AndroDosMediaHandleAccess(reinterpret_cast<void*>(handle));
    if (mode < 0) {
        errno = EBADF;
        return -1;
    }
    return mode == 2 ? O_RDWR : mode == 1 ? O_WRONLY : O_RDONLY;
}

// fsync: the file's data and metadata to disk (the CRT's _commit, which is
// FlushFileBuffers on the descriptor's handle).
extern "C" int _commit(int);
extern "C" int fsync(int fd) { return _commit(fd); }

// fpathconf(_PC_FILESIZEBITS): NTFS and ReFS files have 64-bit sizes
// (MPEG4Writer chooses 64-bit chunk offsets from it). Other names: EINVAL.
extern "C" long fpathconf(int fd, int name) {
    if (name == 18 /* _PC_FILESIZEBITS */ && _get_osfhandle(fd) != -1) return 64;
    errno = name == 18 ? EBADF : EINVAL;
    return -1;
}

// No preallocation: MPEG4Writer then writes without it, as on a file system
// without fallocate.
extern "C" int fallocate64(int, int, long long, long long) {
    errno = EOPNOTSUPP;
    return -1;
}
