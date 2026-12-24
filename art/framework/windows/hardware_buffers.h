// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Hardware buffers in the resource module (art/framework/GPU-HOST.md,
// "Hardware buffers"): the buffers themselves are the VM module's
// (art/windows/java/framework_buffer.h).
#pragma once
#include "../../windows/java/framework_buffer.h"
#include <vector>
constexpr uint64_t kAndroDosGpuSampled=1u<<8;  // AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE

const AndroDosBufferBridge* AndroDosBuffers();  // null without the VM's module
// A buffer's picture as R, G, B, A in memory: its own memory where it is that already, else
// converted into out (YUV as JFIF's BT.601). Null for a format without colours, or no memory.
// row: pixels from one row to the next.
const uint32_t* AndroDosBufferPixels(const AndroDosBufferView&,std::vector<uint32_t>& out,uint32_t* row);
// buffer_bitmap.cpp: a new reference to the buffer of a bitmap that was made of one, or asked for
// as Config.HARDWARE; null for another.
namespace android {class Bitmap;}
AHardwareBuffer* AndroDosBufferOfBitmap(android::Bitmap&);
