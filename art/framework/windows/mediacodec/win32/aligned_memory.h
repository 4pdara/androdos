#pragma once
// Forced include of the AVC component (c2.android.avc.decoder) on Windows
// (scripts/media-codec-build.py). C2SoftAvcDec.cpp gives libavc bionic's
// memalign() and releases those blocks with free(), its only free() call
// (ivd_aligned_free); libavc asks for 128-byte alignment, which the Windows
// C runtime gives only through _aligned_malloc, whose blocks must be released
// with _aligned_free. In this one unit the pair therefore maps to the CRT's
// aligned pair. Included first, after the C and C++ library headers that
// declare free(), so their declarations are not renamed.
#include <malloc.h>
#include <stdlib.h>
#ifdef __cplusplus
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
#include <functional>
#endif
static inline void* androdos_avc_memalign(size_t alignment, size_t size) { return _aligned_malloc(size, alignment); }
static inline void androdos_avc_aligned_free(void* block) { _aligned_free(block); }
#define memalign androdos_avc_memalign
#define free androdos_avc_aligned_free
