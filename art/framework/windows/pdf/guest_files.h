// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
// Included first in the original units that read and write the descriptors
// Java gave them (libpdfclient's document.cc, file.cc and linux_fileops.cc;
// PdfEditor.cpp and PdfUtils.cpp): these are numbers of libcore's table
// (art/windows/java/owned_files.cpp), not of the C runtime.
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <sys/types.h>
#include <unistd.h>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
extern "C" long AndroDosPdfSeek(int fd, long offset, int whence);
extern "C" long AndroDosPdfRead(int fd, void* buffer, size_t size);
extern "C" long AndroDosPdfReadAt(int fd, void* buffer, size_t size, unsigned long position);
extern "C" long AndroDosPdfWrite(int fd, const void* buffer, size_t size);
extern "C" int AndroDosPdfSync(int fd);
extern "C" int AndroDosPdfClose(int fd);
#define lseek(fd, offset, whence) AndroDosPdfSeek(fd, offset, whence)
#define read(fd, buffer, size) AndroDosPdfRead(fd, buffer, size)
#define pread(fd, buffer, size, position) AndroDosPdfReadAt(fd, buffer, size, position)
#define write(fd, buffer, size) AndroDosPdfWrite(fd, buffer, size)
#define fsync(fd) AndroDosPdfSync(fd)
#define close(fd) AndroDosPdfClose(fd)
