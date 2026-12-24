// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The times of a file, set by its number and by its name (futimens, utimensat; utime and utimes go
// through the same call). Browsers keep the order of their caches so, and archives their dates. "" is right.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const char* file_times(const char* path) {
    static char text[160];
    const struct timespec old[2] = { { 1000000000, 123456700 }, { 1100000000, 765432100 } };
    const struct timespec one[2] = { { 0, UTIME_OMIT }, { 1200000000, 0 } }, now[2] = { { 0, UTIME_NOW }, { 0, UTIME_OMIT } };
    const struct timespec wrong[2] = { { 1, 2000000000 }, { 1, 0 } };
    struct stat s;
    text[0] = 0;
    const int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    const time_t begin = time(NULL);
#define FT_WRONG(what) do { snprintf(text, sizeof text, "%s: errno %d, times %lld.%09ld %lld.%09ld", what, errno, \
        (long long)s.st_atim.tv_sec, s.st_atim.tv_nsec, (long long)s.st_mtim.tv_sec, s.st_mtim.tv_nsec); goto done; } while (0)
    memset(&s, 0, sizeof s);
    if (fd < 0) FT_WRONG("open");
    if (futimens(fd, old) || fstat(fd, &s) || memcmp(&s.st_atim, &old[0], sizeof old[0]) || memcmp(&s.st_mtim, &old[1], sizeof old[1])) FT_WRONG("futimens");
    if (utimensat(AT_FDCWD, path, one, 0) || stat(path, &s) || s.st_atim.tv_sec != 1000000000 || s.st_mtim.tv_sec != 1200000000) FT_WRONG("one of them");
    if (utimensat(AT_FDCWD, path, now, 0) || stat(path, &s) || s.st_atim.tv_sec < begin - 2 || s.st_mtim.tv_sec != 1200000000) FT_WRONG("the other, now");
    if (futimens(fd, NULL) || fstat(fd, &s) || s.st_mtim.tv_sec < begin - 2) FT_WRONG("both, now");
    if (futimens(fd, wrong) != -1 || errno != EINVAL) FT_WRONG("a wrong one");
    if (unlink(path) || utimensat(AT_FDCWD, path, NULL, 0) != -1 || errno != ENOENT) FT_WRONG("a file that is not there");
done:
    if (fd >= 0) close(fd);
    return text;
}
