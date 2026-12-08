#pragma once
// Forced include of SoundPool's Sound.cpp on Windows (scripts/media-codec-build.py).
// SoundPool duplicates the descriptor SoundPool.load hands it with
// fcntl(fd, F_DUPFD_CLOEXEC, 0); the descriptor is the app's libcore one, and
// the C runtime has no fcntl. The duplicate is made as NuMediaExtractor's is
// (jni/guest_fd.cpp): a C runtime descriptor over the same file.
#include <fcntl.h>
#ifdef __cplusplus
extern "C" {
#endif
int AndroDosMediaGuestDup(int fd);
#ifdef __cplusplus
}
#endif
#ifndef F_DUPFD_CLOEXEC
#define F_DUPFD_CLOEXEC 1030
#endif
#define fcntl(fd, command, argument) ((command) == F_DUPFD_CLOEXEC ? AndroDosMediaGuestDup(fd) : -1)
