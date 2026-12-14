// SPDX-License-Identifier: Apache-2.0
// Stand-in for libEGL's private/EGL/display.h (EGLImpl's getInitCount), for
// the app GL layer (app_gl.cpp keeps Android's per-display initialize count).
#pragma once
#include <EGL/egl.h>
namespace android {
EGLint egl_get_init_count(EGLDisplay dpy);
}
