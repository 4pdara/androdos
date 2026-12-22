// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// File descriptors an app passes to the media framework (MediaExtractor's
// setDataSource(FileDescriptor), AssetFileDescriptor, SoundPool.load) are
// descriptors of the app's libcore table (art/windows/java/owned_files.cpp),
// not C runtime descriptors. NuMediaExtractor duplicates the descriptor it is
// given and libdatasource's FileSource reads the duplicate with the C
// library; the duplicate made here (NuMediaExtractor.cpp is compiled with
// dup -> AndroDosMediaGuestDup) is a C runtime descriptor over a new handle
// to the same file, from libcore (AndroDosGuestFileHandle). As with a POSIX
// dup, it shares the file position. A descriptor that is a C runtime one
// already (the host's own) is duplicated by the C library.
//
// The two numberings can overlap, so the caller says which one it means:
// the NDK's AMediaExtractor_setDataSourceFd takes a native descriptor (the C
// runtime one SoundPool's Sound made with fcntl), and jni/ndk_host.cpp marks
// its call on this thread as such; everything else (the JNI) passes the
// app's descriptors.
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <cerrno>
#include <cstdio>

namespace {
thread_local bool host_descriptors = false;
using GuestFileHandle = HANDLE (*)(int);
GuestFileHandle guest_file_handle() {
    static GuestFileHandle function = [] {
        HMODULE javacore = GetModuleHandleW(L"libjavacore.so");
        return javacore ? reinterpret_cast<GuestFileHandle>(GetProcAddress(javacore, "AndroDosGuestFileHandle")) : nullptr;
    }();
    return function;
}
}  // namespace

extern "C" int AndroDosMediaHandleAccess(void* handle);   // win32/posix_compat.cpp

extern "C" void AndroDosMediaHostDescriptors(bool host) { host_descriptors = host; }

// fcntl(F_GETFL) of an app descriptor: MediaMuxer's JNI and WebmWriter check
// that the descriptor the app passed was opened for writing (milestone 3).
extern "C" int fcntl(int fd, int command, ...);   // win32/posix_compat.cpp
extern "C" int AndroDosMediaGuestFcntl(int fd, int command, ...) {
    if (command != 3 /* F_GETFL */ || host_descriptors) return fcntl(fd, command);
    if (GuestFileHandle function = guest_file_handle()) {
        if (HANDLE handle = function(fd)) {
            const int access = AndroDosMediaHandleAccess(handle);
            CloseHandle(handle);
            if (access >= 0) return access == 2 ? O_RDWR : access == 1 ? O_WRONLY : O_RDONLY;
        }
    }
    errno = EBADF;
    return -1;
}

// lseek64 of an app descriptor: MediaWriter::isFdOpenModeValid (MediaMuxer
// creating its writer, and WebmWriter's own check) seeks the descriptor the
// app passed to its start to verify it is seekable (milestone 3). As with
// POSIX, the position is the file's, which the handle copy shares.
extern "C" long long AndroDosMediaGuestLseek64(int fd, long long offset, int whence) {
    if (host_descriptors) return _lseeki64(fd, offset, whence);
    if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) {
        errno = EINVAL;
        return -1;
    }
    if (GuestFileHandle function = guest_file_handle()) {
        if (HANDLE handle = function(fd)) {
            LARGE_INTEGER distance, position;
            distance.QuadPart = offset;
            const DWORD method = whence == SEEK_SET ? FILE_BEGIN : whence == SEEK_CUR ? FILE_CURRENT : FILE_END;
            const BOOL moved = SetFilePointerEx(handle, distance, &position, method);
            CloseHandle(handle);
            if (moved) return position.QuadPart;
            errno = EINVAL;
            return -1;
        }
    }
    errno = EBADF;
    return -1;
}

// open() of libdatasource's FileSource (compiled with open ->
// AndroDosMediaGuestOpen): the path an app gives MediaExtractor.setDataSource,
// "/data/user/0/..." for a file of its own, which only libcore's file system
// (AndroDosGuestOpenForReading, owned_files.cpp) can find. Without libcore, in
// the build's own tools, the name is the host's.
extern "C" int AndroDosMediaGuestOpen(const char* name, int flags, ...) {
    using GuestOpen = HANDLE (*)(const char*);
    HMODULE javacore = GetModuleHandleW(L"libjavacore.so");
    if (!javacore) return _open(name, flags | _O_BINARY);
    static const GuestOpen guest_open = reinterpret_cast<GuestOpen>(GetProcAddress(javacore, "AndroDosGuestOpenForReading"));
    if ((flags & (_O_WRONLY | _O_RDWR)) || !guest_open) {
        errno = EACCES;
        return -1;
    }
    HANDLE handle = guest_open(name);
    if (!handle) {
        const DWORD error = GetLastError();
        errno = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? ENOENT : error == ERROR_INVALID_NAME ? EINVAL : EACCES;
        return -1;
    }
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_RDONLY | _O_BINARY);
    if (fd < 0) CloseHandle(handle);
    return fd;
}

extern "C" int AndroDosMediaGuestDup(int fd) {
    if (host_descriptors) return _dup(fd);
    if (GuestFileHandle function = guest_file_handle()) {
        if (HANDLE handle = function(fd)) {
            // The access the app's descriptor has (MediaMuxer writes through its duplicate).
            const int access = AndroDosMediaHandleAccess(handle);
            const int mode = access == 2 ? _O_RDWR : access == 1 ? _O_WRONLY : _O_RDONLY;
            const int copy = _open_osfhandle(reinterpret_cast<intptr_t>(handle), mode | _O_BINARY);
            if (copy < 0) CloseHandle(handle);
            return copy;
        }
    }
    return _dup(fd);
}
