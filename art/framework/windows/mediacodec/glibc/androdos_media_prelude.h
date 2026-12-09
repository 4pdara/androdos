#pragma once
// Forced first include of the media units in the Linux reference build
// (scripts/media-codec-build.py --target linux): bionic's sys/cdefs.h
// __unused, which glibc does not define, and the headers Android's libc++
// gives these units transitively and libstdc++ does not (the Windows
// prelude includes the same ones).
#ifndef __unused
#define __unused __attribute__((__unused__))
#endif
// bionic's <sys/cdefs.h> includes <android/api-level.h> everywhere.
#include <android/api-level.h>
// bionic's <stdlib.h> declares memalign (<malloc.h>); C2SoftAvcDec.cpp calls it.
#include <malloc.h>
// MediaMuxer and its writers test a descriptor's access mode (fcntl F_GETFL).
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#ifdef __cplusplus
#include <cstdint>
#include <cstring>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <mutex>
#include <algorithm>
#endif
