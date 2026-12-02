#pragma once
#include <stddef.h>
#define ANDRODOS_MAP_LOW4G 0x08000000
extern "C" int androdos_art_mprotect(void*, size_t, int);
