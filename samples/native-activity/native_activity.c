/* A genuine native-only NativeActivity application. No JNI, libc or private probe API. */
#include <android/native_activity.h>
#include <android/native_window.h>
#include <android/log.h>
#include <stdint.h>
#include <stddef.h>

_Static_assert(sizeof(void*) == 8, "Only verified ELF64 native ABIs are supported");
_Static_assert(sizeof(ANativeActivity) == 80, "NativeActivity ABI size changed");
_Static_assert(offsetof(ANativeActivity, sdkVersion) == 48, "NativeActivity SDK field moved");
_Static_assert(offsetof(ANativeActivity, instance) == 56, "NativeActivity instance field moved");
_Static_assert(sizeof(ANativeWindow_Buffer) == 48, "Native window buffer ABI changed");

#ifndef SAMPLE_VARIANT
#define SAMPLE_VARIANT 0
#endif

static void window_created(ANativeActivity* activity, ANativeWindow* window) {
    (void)activity;
    ANativeWindow_Buffer buffer;
    if (ANativeWindow_getWidth(window) != 256 || ANativeWindow_getHeight(window) != 192 ||
        ANativeWindow_getFormat(window) != WINDOW_FORMAT_RGBA_8888) return;
    if (ANativeWindow_lock(window, &buffer, (ARect*)0) != 0) return;
    if (buffer.width == 256 && buffer.height == 192 && buffer.stride >= 256 &&
        buffer.format == WINDOW_FORMAT_RGBA_8888 && buffer.bits != (void*)0) {
        for (int32_t y = 0; y < buffer.height; ++y) {
            uint32_t* row = (uint32_t*)buffer.bits + (uint32_t)y * (uint32_t)buffer.stride;
            for (int32_t x = 0; x < buffer.width; ++x) {
                uint32_t r = SAMPLE_VARIANT ? 0xd0u : 0x20u;
                uint32_t b = SAMPLE_VARIANT ? 0x20u : 0xd0u;
                uint32_t g = (uint32_t)(x + y) & 0xffu;
                row[x] = r | (g << 8) | (b << 16) | 0xff000000u;
            }
        }
    }
    ANativeWindow_unlockAndPost(window);
}

__attribute__((visibility("default")))
void ANativeActivity_onCreate(ANativeActivity* activity, void* saved_state, size_t saved_state_size) {
    (void)saved_state;
    (void)saved_state_size;
    activity->callbacks->onNativeWindowCreated = window_created;
    __android_log_write(ANDROID_LOG_INFO, "AndroDosSample", "NativeActivity onCreate from signed APK");
}
