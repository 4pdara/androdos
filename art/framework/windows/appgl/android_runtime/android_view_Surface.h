// SPDX-License-Identifier: Apache-2.0
// Stand-in for libandroid_runtime's android_view_Surface.h (only what the
// original GL JNI uses), for the app GL layer (art/framework/windows/app_gl.h).
#pragma once
#include <jni.h>
#include <system/window.h>
#include <utils/StrongPointer.h>
namespace android {
// The ANativeWindow over the buffer queue behind an android.view.Surface
// (app_gl.cpp), or null when the Surface has none.
sp<ANativeWindow> android_view_Surface_getNativeWindow(JNIEnv* env, jobject surface);
}
