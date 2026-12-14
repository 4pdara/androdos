// SPDX-License-Identifier: Apache-2.0
// Stand-in for libgui's Surface.h (only what the original GL JNI uses), for
// the app GL layer (app_gl.h), in an inline namespace of its own (the media
// host has its own android::Surface stand-in). The JNI makes a Surface only
// from a SurfaceTexture's producer, which SurfaceTexture_getProducer never
// gives here, so no Surface is ever constructed.
#pragma once
#include <system/window.h>
#include <ui/ANativeObjectBase.h>
#include <utils/RefBase.h>
#include <utils/StrongPointer.h>
namespace android {
inline namespace androdos_app_gl_standin {
class IGraphicBufferProducer : public virtual RefBase {};
class Surface : public ANativeObjectBase<ANativeWindow, Surface, RefBase> {
public:
    Surface(const sp<IGraphicBufferProducer>&, bool) {}
};
}
}
