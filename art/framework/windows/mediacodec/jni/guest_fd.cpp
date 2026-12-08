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

extern "C" void AndroDosMediaHostDescriptors(bool host) { host_descriptors = host; }

extern "C" int AndroDosMediaGuestDup(int fd) {
    if (host_descriptors) return _dup(fd);
    if (GuestFileHandle function = guest_file_handle()) {
        if (HANDLE handle = function(fd)) {
            const int copy = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_RDONLY | _O_BINARY);
            if (copy < 0) CloseHandle(handle);
            return copy;
        }
    }
    return _dup(fd);
}
