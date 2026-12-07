// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): libbinder's MemoryHeapBase as the original AudioTrack
// JNI creates it (size, flags, name): zeroed process memory, freed with the
// heap. MAP_FAILED is defined for the JNI's check.
#pragma once
#include <cstddef>
#include <cstdint>
#include <utils/RefBase.h>
#ifndef MAP_FAILED
#define MAP_FAILED (reinterpret_cast<void*>(-1))
#endif

namespace android {
class MemoryHeapBase : public virtual RefBase {
public:
    MemoryHeapBase(size_t size, uint32_t flags = 0, const char* name = nullptr);
    ~MemoryHeapBase() override;
    void* getBase() const { return mBase; }
    size_t getSize() const { return mSize; }
private:
    void* mBase = nullptr;
    size_t mSize = 0;
};
}  // namespace android
