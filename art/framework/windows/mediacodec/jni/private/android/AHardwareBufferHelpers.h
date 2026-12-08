#pragma once
// libnativewindow's AHardwareBuffer/GraphicBuffer conversions (gralloc).
#include <android/hardware_buffer.h>
#include <ui/GraphicBuffer.h>
namespace android {
inline AHardwareBuffer* AHardwareBuffer_from_GraphicBuffer(GraphicBuffer*) { return nullptr; }
inline GraphicBuffer* AHardwareBuffer_to_GraphicBuffer(AHardwareBuffer*) { return nullptr; }
}  // namespace android
