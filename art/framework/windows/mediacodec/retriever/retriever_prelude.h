// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What the retriever's original sources take from bionic and from headers
// Android's libraries bring in: included before each of them.
#pragma once
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <queue>

#ifndef __packed
#define __packed __attribute__((packed))
#endif

// bionic's strlcat: `destination` has room for `size` bytes with its end.
inline size_t strlcat(char* destination, const char* source, size_t size) {
    const size_t used = strnlen(destination, size), added = std::strlen(source);
    if (used == size) return size + added;
    const size_t copied = added < size - used ? added : size - used - 1;
    std::memcpy(destination + used, source, copied);
    destination[used + copied] = 0;
    return used + added;
}
