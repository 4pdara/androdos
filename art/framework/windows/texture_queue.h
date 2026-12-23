// SPDX-License-Identifier: Apache-2.0
// A SurfaceTexture's native object (art/framework/GPU-HOST.md, "TextureView and
// SurfaceTexture"): its reference to the buffer queue in the compositor
// (framework_surface.cpp) and what its two possible consumers keep, the app's
// OpenGL ES context (surface_texture.cpp) or HWUI's texture layer
// (hwui_texture_layer.cpp).
#pragma once
#include <android/surface_texture.h>
#include <jni.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include "framework_gpu.h"

struct ASurfaceTexture {
    std::atomic<int> refs{1};
    const AndroDosNativeWindowBridge* bridge=nullptr;void* queue=nullptr;
    std::mutex lock;
    // The app's context (updateTexImage): the external texture's name, and the
    // texture and EGLImage its contents come from.
    bool attached=false;unsigned texture=0,source=0;void* context=nullptr;void* image=nullptr;
    int source_width=0,source_height=0;
    uint64_t number=0;int64_t time_ns=0;  // the frame a consumer took last
    ~ASurfaceTexture(){if(bridge && queue)bridge->release(queue);}
};
const AndroDosNativeWindowBridge* AndroDosWindowBridge();  // app_gl.cpp
// A new reference to the queue behind a SurfaceTexture, or null.
void* AndroDosSurfaceTextureQueue(JNIEnv* env,jobject surface_texture);
// app_gl.cpp: an acquired window over a queue, whose reference it takes; and a
// Java Surface over a window's queue, or null.
ANativeWindow* AndroDosWindowOfQueue(void* queue);
void* AndroDosQueueOfWindow(ANativeWindow* window);  // a new reference, or null
void AndroDosAcquireWindow(ANativeWindow* window);
void AndroDosReleaseWindow(ANativeWindow* window);
jobject AndroDosSurfaceOfWindow(JNIEnv* env,ANativeWindow* window);
