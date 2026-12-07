// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the IMemory subset of libbinder that the original
// AudioTrack JNI uses for MODE_STATIC tracks. The memory is in this process
// (there is no ashmem and no audio server process to share it with).
#pragma once
#include <cstddef>
#include <utils/RefBase.h>

namespace android {
class IMemory : public virtual RefBase {
public:
    virtual void* unsecurePointer() const = 0;
    virtual size_t size() const = 0;
};
}  // namespace android
