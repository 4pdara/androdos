// SPDX-License-Identifier: Apache-2.0
// Stand-in for libandroid_runtime's android_graphics_SurfaceTexture.h (only
// what the original GL JNI uses), for the app GL layer (app_gl.h). The
// declarations are in an inline namespace of their own: other stand-ins of
// the resource module (the media host's) declare android::Surface too.
#pragma once
#include <jni.h>
#include <gui/Surface.h>
#include <utils/StrongPointer.h>
namespace android {
inline namespace androdos_app_gl_standin {
// A SurfaceTexture (TextureView) has no producer the compositor knows:
// always null (app_gl.cpp), which the JNI reports as an invalid surface.
sp<IGraphicBufferProducer> SurfaceTexture_getProducer(JNIEnv* env, jobject surfaceTexture);
}
}
