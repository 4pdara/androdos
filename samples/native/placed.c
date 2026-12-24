// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libplaced.so: the library that reserved_address.h loads into address space it reserved.
#include <stddef.h>

static int started;
static int seven(void) { return 7; }
static int (*const table[])(void) = {seven};  // needs a relocation
static char zeros[70000];

__attribute__((constructor)) static void start(void) { started = 30; }

__attribute__((visibility("default"))) int placed_value(void) {
    for (size_t i = 0; i < sizeof zeros; i += 4096)
        if (zeros[i]) return -1;
    zeros[1] = 5;
    int (*const volatile* call)(void) = table;
    return started + call[0]() + zeros[1];  // 42
}
