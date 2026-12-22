// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
// Included first in every PDFium unit (scripts/pdf-windows-build.py). PDFium is
// built as Android builds it: its own rasterizer and fonts, no GDI, no
// printing. Only wchar_t is Windows' 16-bit one.
#include <malloc.h>
#include <stdlib.h>
#define ANDROID 1
#define WCHAR_T_IS_16_BIT 1
// FX_AlignedAlloc's call on Android; its result goes to free().
#define memalign(alignment, size) ((alignment) <= 16 ? malloc(size) : nullptr)
#ifdef ANDRODOS_PDF_BOUNDED_HEAP
// PDFium's allocator (core/fxcrt/fx_memory_malloc.cpp): what one app's PDF
// documents may hold together is bounded (pdf_host.cpp).
extern "C" void* AndroDosPdfMalloc(size_t);
extern "C" void* AndroDosPdfCalloc(size_t, size_t);
extern "C" void* AndroDosPdfRealloc(void*, size_t);
extern "C" void AndroDosPdfFree(void*);
#include <limits>
#define malloc AndroDosPdfMalloc
#define calloc AndroDosPdfCalloc
#define realloc AndroDosPdfRealloc
#define free AndroDosPdfFree
#endif
