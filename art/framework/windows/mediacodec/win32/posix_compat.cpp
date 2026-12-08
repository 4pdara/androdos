// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// POSIX functions that bionic provides and the Windows C runtime does not,
// as the media units use them (declared in androdos_media_prelude.h).
#include <cctype>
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
