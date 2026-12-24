// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android_dlopen_ext into address space that the app reserved, as Chromium's own linker loads a
// browser's library: it reads the ELF header at the reserved address afterwards. C and C++, x86_64
// and arm64; both test apps run it. reserved_address() is right with "" and else says what was wrong.
#pragma once
#include <android/dlext.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

static const char* reserved_address(void) {
    enum { RA_PAGE = 4096, RA_SIZE = 16 << 20 };
    static char wrong[300];
    char* space = (char*)mmap(NULL, RA_SIZE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (space == MAP_FAILED) return "mmap of the space";
    android_dlextinfo info;
    memset(&info, 0, sizeof info);
    info.flags = ANDROID_DLEXT_RESERVED_ADDRESS;
    info.reserved_addr = space;
    info.reserved_size = RA_PAGE;
    if (android_dlopen_ext("libplaced.so", RTLD_NOW, &info)) return "a space too small for the library was taken";
    const char* error = dlerror();
    if (!error || !strstr(error, "reserved address space")) {
        snprintf(wrong, sizeof wrong, "too small a space: %s", error ? error : "no error");
        return wrong;
    }
    info.reserved_size = RA_SIZE;
    void* library = android_dlopen_ext("libplaced.so", RTLD_NOW, &info);
    if (!library) {
        snprintf(wrong, sizeof wrong, "android_dlopen_ext: %s", dlerror());
        return wrong;
    }
    if (memcmp(space, "\177ELF", 4)) return "no ELF header at the reserved address";
    int (*value)(void) = (int (*)(void))dlsym(library, "placed_value");
    if (!value) return "dlsym";
    if ((char*)value < space || (char*)value >= space + RA_SIZE) return "the library is somewhere else";
    Dl_info where;
    if (!dladdr((void*)value, &where) || where.dli_fbase != (void*)space) return "dladdr";
    const int got = value();
    if (got != 42) {
        snprintf(wrong, sizeof wrong, "the library's code gives %d", got);
        return wrong;
    }
    info.flags = ANDROID_DLEXT_RESERVED_ADDRESS_HINT;  // it is loaded: the same library, wherever it is
    info.reserved_addr = space + RA_SIZE / 2;
    if (android_dlopen_ext("libplaced.so", RTLD_NOW, &info) != library) return "loaded twice";
    return "";
}
