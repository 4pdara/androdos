// SPDX-License-Identifier: Apache-2.0
// Software Canvas binding for android.view.Surface (A2, art/framework/WINDOW-HOST.md).
// The engine's Surface.lockCanvas owns a 32-bit BGRA buffer; this binds it to
// the original Java Canvas (its HWUI SkiaCanvas) the way the platform's
// ACanvas_setBuffer does, and clips to the dirty rectangle. A null buffer
// detaches the Canvas on unlockCanvasAndPost.
#include <jni.h>
#include <hwui/Canvas.h>
#include "GraphicsJNI.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkClipOp.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImageInfo.h"

extern "C" __declspec(dllexport) int AndroDosCanvasBindPixels(JNIEnv* env,jobject java_canvas,void* pixels,int width,int height,
        int stride,int left,int top,int right,int bottom) {
    if(!env || !java_canvas)return 1;
    android::Canvas* canvas=GraphicsJNI::getNativeCanvas(env,java_canvas);
    if(!canvas)return 1;
    SkBitmap bitmap;
    if(pixels) {
        if(width<=0 || height<=0 || stride<width*4 || left<0 || top<0 || right>width || bottom>height || left>=right || top>=bottom)return 1;
        const auto info=SkImageInfo::Make(width,height,kN32_SkColorType,kPremul_SkAlphaType,SkColorSpace::MakeSRGB());
        if(!bitmap.installPixels(info,pixels,static_cast<size_t>(stride)))return 1;
    }
    canvas->setBitmap(bitmap);
    if(pixels)canvas->clipRect(static_cast<float>(left),static_cast<float>(top),static_cast<float>(right),static_cast<float>(bottom),SkClipOp::kIntersect);
    return 0;
}
