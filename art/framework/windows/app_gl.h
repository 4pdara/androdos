// SPDX-License-Identifier: Apache-2.0
// App GL (art/windows/NDK-HOST.md, "EGL and OpenGL ES for apps"): EGL and OpenGL ES for apps, over ANGLE
// (the A5 path HWUI draws through), for the original android.opengl and
// com.google.android.gles_jni JNI (EGL14, EGL15, EGLExt, GLES10 to GLES32,
// EGL10's EGLImpl and GLImpl) and for apps' ELF libraries that link
// libEGL.so and libGLESv1_CM/v2/v3.so (app_native.cpp, through the System V
// table below).
//
// Every EGL and GLES entry point the original headers declare is a slot of
// one table (androdos_app_gl), named as the function. The original JNI units
// are compiled with app_gl_rename.h, which makes each call through its slot;
// a slot starts at a loader that loads ANGLE once and fills the table: an
// ANGLE entry point, this layer's own EGL function (displays, window
// surfaces, the Android EGL behaviour apps rely on) or, for a function ANGLE
// does not have, the loud stub (the process stops naming it).
#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <GLES3/gl3.h>
#include <GLES3/gl31.h>
#include <GLES3/gl32.h>
#include <GLES3/gl3ext.h>
#include <jni.h>
#include <cstdint>

struct AndroDosAppGlTable {
#define ANDRODOS_APP_GL(name) decltype(&::name) name;
#include "app_gl_names.inc"  // generated from the headers above (framework-jni-windows-build.py)
#undef ANDRODOS_APP_GL
};
extern AndroDosAppGlTable androdos_app_gl;

#include "ndk_windows.h"
// Exported by the resource module (C linkage):
//   const AndroDosNdkWindows* AndroDosNdkWindowFunctions();
//   void* AndroDosAppGlSysvSymbol(const char* name);  the System V entry point
//       of an EGL or GLES function, or null
//   int AndroDosAppGlAvailable();                      1 when the app GL layer is built in
