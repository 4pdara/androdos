// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The seals of a memory file (memfd_create, F_ADD_SEALS), as Chromium's shared memory uses them. The same
// checks pass on Linux. seals() is right with "" and else says what was wrong.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

static const char* seals(void) {
    static char text[160];
    enum { ALLOW = 2, GET = 1034, ADD = 1033, SEAL = 1, SHRINK = 2, GROW = 4, FUTURE = 16, SIZE = 8192 };
#define SE_WRONG(...) do { snprintf(text, sizeof text, __VA_ARGS__); return text; } while (0)
#define SE_REFUSED(call) (errno = 0, (long)(call) == -1 && errno == EPERM)
    int file = (int)syscall(__NR_memfd_create, "plain", 0);
    if (file < 0 || fcntl(file, GET) != SEAL) SE_WRONG("without sealing: %d", errno);
    if (!SE_REFUSED(fcntl(file, ADD, GROW))) SE_WRONG("sealed without leave: %d", errno);
    close(file);
    file = (int)syscall(__NR_memfd_create, "sealed", 1 | ALLOW);
    if (file < 0 || ftruncate(file, SIZE) != 0) SE_WRONG("memfd_create %d", errno);
    if (fcntl(file, GET) != 0 || fcntl(file, ADD, GROW | SHRINK) != 0 || fcntl(file, GET) != (GROW | SHRINK)) SE_WRONG("size: %d", errno);
    if (!SE_REFUSED(ftruncate(file, 2 * SIZE)) || !SE_REFUSED(ftruncate(file, 1)) || ftruncate(file, SIZE) != 0) SE_WRONG("resized: %d", errno);
    if (pwrite(file, "ab", 2, 0) != 2 || !SE_REFUSED(pwrite(file, "ab", 2, SIZE))) SE_WRONG("written past the end: %d", errno);
    char* before = (char*)mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
    if (before == MAP_FAILED) SE_WRONG("map %d", errno);
    if (fcntl(file, ADD, FUTURE) != 0 || fcntl(file, GET) != (GROW | SHRINK | FUTURE)) SE_WRONG("future writes: %d", errno);
    if (!SE_REFUSED(mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0)) || !SE_REFUSED(pwrite(file, "ab", 2, 0))) SE_WRONG("written after the seal: %d", errno);
    const char* after = (const char*)mmap(NULL, SIZE, PROT_READ, MAP_SHARED, file, 0);
    if (after == MAP_FAILED) SE_WRONG("read map %d", errno);
    before[5] = 'x';  // the mapping from before still writes
    if (after[0] != 'a' || after[5] != 'x') SE_WRONG("the maps differ");
    munmap(before, SIZE); munmap((void*)after, SIZE); close(file);
    file = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    errno = 0;
    if (file < 0 || fcntl(file, GET) != -1 || errno != EINVAL) SE_WRONG("another file: %d", errno);
    close(file);
    return "";
}
