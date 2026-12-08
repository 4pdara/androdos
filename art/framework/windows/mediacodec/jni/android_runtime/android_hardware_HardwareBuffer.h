#pragma once
// core/jni's android.hardware.HardwareBuffer bridge. Hardware buffers are
// gralloc buffers (mediacodec/c2_graphic.cpp: none here), so none is made.
#include <jni.h>
#include <android/hardware_buffer.h>
namespace android {
AHardwareBuffer* android_hardware_HardwareBuffer_getNativeHardwareBuffer(JNIEnv* env, jobject hardwareBufferObj);
jobject android_hardware_HardwareBuffer_createFromAHardwareBuffer(JNIEnv* env, AHardwareBuffer* hardwareBuffer);
}  // namespace android
