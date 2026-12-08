// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the IMemory subset of libbinder that the original
// AudioTrack JNI uses for MODE_STATIC tracks. The memory is in this process
// (there is no ashmem and no audio server process to share it with).
#pragma once
// The media framework's interfaces (IMediaSource, IDataSource) name the same
// type, as an IInterface (binder/IInterface.h: no transactions in process).
#include <cstddef>
#include <sys/types.h>
#include <binder/IInterface.h>
#include <utils/RefBase.h>

namespace android {
// The heap an IMemory is a piece of (libbinder: an ashmem region).
class IMemoryHeap : public IInterface {
public:
    virtual void* getBase() const = 0;
    virtual size_t getSize() const = 0;
};
class IMemory : public IInterface {
public:
    // The heap of this piece, when it has one (ashmem, shared with another process): none here.
    virtual sp<IMemoryHeap> getMemory(ssize_t* offset = nullptr, size_t* size = nullptr) const {
        if (offset) *offset = 0;
        if (size) *size = 0;
        return nullptr;
    }
    virtual void* unsecurePointer() const = 0;
    virtual size_t size() const = 0;
    virtual ssize_t offset() const { return 0; }
    void* pointer() const { return unsecurePointer(); }
};
}  // namespace android
