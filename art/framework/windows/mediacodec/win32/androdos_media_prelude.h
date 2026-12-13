#pragma once
// Forced first include of the media units on Windows (scripts/media-codec-build.py).
// Android's C library (bionic) and C++ library (libc++) give these units
// declarations MinGW's CRT and libstdc++ do not, or not transitively:
// - bionic's sys/cdefs.h __unused and the GNU extensions of its stdio.h;
// - headers libc++ pulls in transitively (<limits>, <memory>, <cstring>...);
// - POSIX functions bionic has and the CRT lacks (posix_compat.cpp).
// No original source is changed; this only supplies what the platform would.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#ifndef __unused
#define __unused __attribute__((__unused__))
#endif
// bionic's <sys/cdefs.h> includes <android/api-level.h> everywhere.
#include <android/api-level.h>
// BSD integer types of bionic's <sys/types.h>.
typedef uint8_t u_int8_t;
typedef uint16_t u_int16_t;
typedef uint32_t u_int32_t;
typedef uint64_t u_int64_t;
// POSIX identity types of bionic's <sys/types.h>.
typedef uint32_t id_t;
typedef uint32_t uid_t;
typedef uint32_t gid_t;
// bionic's open() flag. The Windows C runtime has no large-file distinction
// (its descriptors are 64-bit capable), but it opens files in text mode by
// default: CR LF folded and Ctrl-Z read as end of file. The one open() of
// these sources that passes O_LARGEFILE is libdatasource's FileSource, which
// reads a media file, so the flag stands for _O_BINARY (0x8000) here.
#define O_LARGEFILE 0x8000
#ifndef S_IFLNK
#define S_IFLNK 0120000
#endif
#include <assert.h>
#ifdef __cplusplus
#include <cstdint>
#include <cstring>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <mutex>
#include <algorithm>
extern "C" {
#endif
char* strcasestr(const char* haystack, const char* needle);
void* memrchr(const void* buffer, int c, size_t size);
void* memmem(const void* haystack, size_t haystack_size, const void* needle, size_t needle_size);
int lstat(const char* path, struct stat* out);
ssize_t readlink(const char* path, char* buffer, size_t size);
size_t strlcpy(char* destination, const char* source, size_t size);
// No load average on Windows: -1, as bionic returns when /proc/loadavg is
// unreadable (SoundPool's StreamManager only logs it).
int getloadavg(double* averages, int count);
static inline int getpagesize(void) { return 4096; }
// sysconf (posix_compat.cpp): the CPU count and page size, with glibc's names.
#define _SC_PAGESIZE 30
#define _SC_PAGE_SIZE _SC_PAGESIZE
#define _SC_NPROCESSORS_CONF 83
#define _SC_NPROCESSORS_ONLN 84
long sysconf(int name);
// fcntl (posix_compat.cpp): F_GETFL, the access mode of a C runtime
// descriptor (MediaMuxer's writers check it).
#define F_GETFL 3
int fcntl(int fd, int command, ...);
// No fallocate on Windows (posix_compat.cpp: EOPNOTSUPP, MPEG4Writer then
// writes without preallocation).
#define FALLOC_FL_KEEP_SIZE 0x01
int fallocate64(int fd, int mode, long long offset, long long length);
// fsync and fpathconf(_PC_FILESIZEBITS) for MPEG4Writer (posix_compat.cpp).
#define _PC_FILESIZEBITS 18
int fsync(int fd);
long fpathconf(int fd, int name);
// The app's own identity (android/binder_ibinder.h): an application uid.
static inline uid_t getuid(void) { return 10000; }
static inline uid_t geteuid(void) { return 10000; }
#ifdef __cplusplus
}
#endif
