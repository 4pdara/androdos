// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): libbinder's MemoryBase, a window into a MemoryHeapBase.
#pragma once
#include <binder/IMemory.h>
#include <binder/MemoryHeapBase.h>
#include <sys/types.h>

namespace android {
class MemoryBase : public IMemory {
public:
    MemoryBase(const sp<MemoryHeapBase>& heap, ssize_t offset, size_t size)
        : mHeap(heap), mOffset(offset), mSize(size) {}
    void* unsecurePointer() const override {
        return mHeap == nullptr ? nullptr : static_cast<char*>(mHeap->getBase()) + mOffset;
    }
    size_t size() const override { return mSize; }
private:
    sp<MemoryHeapBase> mHeap;
    ssize_t mOffset;
    size_t mSize;
};
}  // namespace android
