#pragma once
#include <stdint.h>
#include <stddef.h>
/* Public 64-bit Android NDK layout. JNI/asset fields remain unavailable in this native-only subset. */
typedef struct ADNativeActivity {
    void** callbacks;
    void* vm;
    void* env;
    void* clazz;
    const char* internalDataPath;
    const char* externalDataPath;
    int32_t sdkVersion;
    void* instance;
    void* assetManager;
    const char* obbPath;
} ADNativeActivity;
typedef struct ADNativeWindowBuffer {
    int32_t width, height, stride, format;
    void* bits;
    uint32_t reserved[6];
} ADNativeWindowBuffer;
#if defined(__cplusplus)
static_assert(sizeof(ADNativeActivity) == 80);
static_assert(offsetof(ADNativeActivity, sdkVersion) == 48);
static_assert(offsetof(ADNativeActivity, instance) == 56);
static_assert(sizeof(ADNativeWindowBuffer) == 48);
#endif
