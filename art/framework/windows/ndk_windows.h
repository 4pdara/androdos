// SPDX-License-Identifier: Apache-2.0
// The NDK window functions the resource module gives apps' ELF libraries
// (app_gl.cpp), shared with the engine's System V forwarders
// (art/windows/java/app_native.cpp). No GL header: the engine side has none.
#pragma once
#include <jni.h>
#include <cstdint>
struct ANativeWindow;
struct ANativeWindow_Buffer;
struct ARect;
// The NDK window functions for apps' ELF libraries (libandroid.so's
// ANativeWindow_*; app_native.cpp calls them through System V forwarders).
// A window is an ANativeWindow over the buffer queue behind one
// android.view.Surface (the compositor's bridge, framework_surface.cpp).
struct AndroDosNdkWindows {
    uint32_t size;  // sizeof(AndroDosNdkWindows)
    ANativeWindow* (*from_surface)(JNIEnv* env,jobject surface);
    void (*acquire)(ANativeWindow*);
    void (*release)(ANativeWindow*);
    int32_t (*width)(ANativeWindow*);
    int32_t (*height)(ANativeWindow*);
    int32_t (*format)(ANativeWindow*);
    int32_t (*set_buffers_geometry)(ANativeWindow*,int32_t width,int32_t height,int32_t format);
    int32_t (*lock)(ANativeWindow*,ANativeWindow_Buffer* out,ARect* dirty);
    int32_t (*unlock_and_post)(ANativeWindow*);
    // Whether the window is one of this Surface's (each from_surface makes a
    // new window over the Surface's queue).
    bool (*is_surface)(JNIEnv* env,ANativeWindow*,jobject surface);
};
