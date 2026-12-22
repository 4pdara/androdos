// SPDX-License-Identifier: Apache-2.0
// HWUI's texture layer on Windows (art/framework/GPU-HOST.md, "TextureView and
// SurfaceTexture"): uirenderer::DeferredLayerUpdater, the class behind
// android.graphics.TextureLayer, taking the newest frame of a
// SurfaceTexture's queue as a Skia image instead of an AHardwareBuffer. Its
// properties, the Layer and how LayerDrawable draws it are the original's.
#include <DeferredLayerUpdater.h>
#include <SkImage.h>
#include <SkMatrix.h>
#include <SkPixmap.h>
#include <hwui/Paint.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <utils/PaintUtils.h>
#include <android/surface_texture_jni.h>
#include <vector>
#include "texture_queue.h"

namespace android {
namespace uirenderer {

DeferredLayerUpdater::DeferredLayerUpdater(RenderState& renderState)
        : mRenderState(renderState)
        , mBlend(false)
        , mSurfaceTexture(nullptr, [](ASurfaceTexture*) {})
        , mTransform(nullptr)
        , mGLContextAttached(false)
        , mUpdateTexImage(false)
        , mLayer(nullptr) {
    renderState.registerContextCallback(this);
}
DeferredLayerUpdater::~DeferredLayerUpdater() {
    setTransform(nullptr);
    mRenderState.removeContextCallback(this);
    destroyLayer();
}
void DeferredLayerUpdater::setSurfaceTexture(AutoTextureRelease&& consumer) { mSurfaceTexture = std::move(consumer); }
void DeferredLayerUpdater::onContextDestroyed() { destroyLayer(); }
void DeferredLayerUpdater::destroyLayer() {
    if (!mLayer) return;
    mGLContextAttached = false;  // the next apply takes the newest frame again
    mLayer->postDecStrong();
    mLayer = nullptr;
}
void DeferredLayerUpdater::setPaint(const SkPaint* paint) {
    mAlpha = PaintUtils::getAlphaDirect(paint);
    mMode = PaintUtils::getBlendModeDirect(paint);
    if (paint) {
        mColorFilter = paint->refColorFilter();
    } else {
        mColorFilter.reset();
    }
}

namespace {
struct HeldFrame { const AndroDosNativeWindowBridge* bridge; void* frame; };
// The queue's frame as an image that keeps it. An opaque view's layer replaces
// what is below it, so its pixels must be opaque (a device's window is).
sk_sp<SkImage> image_of(ASurfaceTexture& st, bool blend) {
    uint64_t number = 0; const uint32_t* pixels = nullptr; int width = 0, height = 0; int64_t time_ns = 0;
    void* frame = st.bridge->texture_frame(st.queue, 0, &number, &pixels, &width, &height, &time_ns);
    if (!frame) return nullptr;
    {
        std::lock_guard<std::mutex> hold(st.lock);
        st.number = number; st.time_ns = time_ns;
    }
    const size_t count = static_cast<size_t>(width) * height;
    const auto info = SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, blend ? kPremul_SkAlphaType : kOpaque_SkAlphaType, SkColorSpace::MakeSRGB());
    if (!blend) {
        size_t i = 0;
        while (i < count && (pixels[i] >> 24) == 0xFF) ++i;
        if (i < count) {
            auto* opaque = new std::vector<uint32_t>(pixels, pixels + count);
            for (auto& v : *opaque) v |= 0xFF000000u;
            st.bridge->texture_frame_release(frame);
            return SkImages::RasterFromPixmap(SkPixmap(info, opaque->data(), static_cast<size_t>(width) * 4),
                    [](const void*, void* context) { delete static_cast<std::vector<uint32_t>*>(context); }, opaque);
        }
    }
    return SkImages::RasterFromPixmap(SkPixmap(info, pixels, static_cast<size_t>(width) * 4),
            [](const void*, void* context) {
                auto* held = static_cast<HeldFrame*>(context);
                held->bridge->texture_frame_release(held->frame);
                delete held;
            }, new HeldFrame{st.bridge, frame});
}
}  // namespace

void DeferredLayerUpdater::apply() {
    if (!mLayer) {
        mLayer = new Layer(mRenderState, mColorFilter, mAlpha, mMode);
    }
    mLayer->setColorFilter(mColorFilter);
    mLayer->setAlpha(mAlpha, mMode);
    if (!mSurfaceTexture.get()) return;
    if (!mGLContextAttached) {
        mGLContextAttached = true;
        mUpdateTexImage = true;
    }
    if (mUpdateTexImage) {
        mUpdateTexImage = false;
        if (sk_sp<SkImage> image = image_of(*mSurfaceTexture, mBlend)) {
            const bool forceFilter = mWidth != image->width() || mHeight != image->height();
            updateLayer(forceFilter, image, 0, SkRect::MakeEmpty());
        }
    }
    if (mTransform) {
        mLayer->getTransform() = *mTransform;
        setTransform(nullptr);
    }
}
void DeferredLayerUpdater::updateLayer(bool forceFilter, const sk_sp<SkImage>& layerImage, const uint32_t transform,
                                       SkRect currentCrop, float maxLuminanceNits) {
    mLayer->setBlend(mBlend);
    mLayer->setForceFilter(forceFilter);
    mLayer->setSize(mWidth, mHeight);
    mLayer->setCurrentCropRect(currentCrop);
    mLayer->setWindowTransform(transform);
    mLayer->setImage(layerImage);
    mLayer->setMaxLuminanceNits(maxLuminanceNits);
}
void DeferredLayerUpdater::detachSurfaceTexture() {
    if (mSurfaceTexture.get()) {
        destroyLayer();
        mSurfaceTexture = nullptr;
    }
}

}  // namespace uirenderer
}  // namespace android

// android_graphics_TextureLayer.cpp's natives.
namespace {
using android::uirenderer::AutoTextureRelease;
using android::uirenderer::DeferredLayerUpdater;
DeferredLayerUpdater* updater(jlong value) { return reinterpret_cast<DeferredLayerUpdater*>(value); }
jboolean prepare(JNIEnv*, jclass, jlong layer, jint width, jint height, jboolean opaque) {
    bool changed = updater(layer)->setSize(width, height);
    changed |= updater(layer)->setBlend(!opaque);
    return changed ? JNI_TRUE : JNI_FALSE;
}
void set_paint(JNIEnv*, jclass, jlong layer, jlong paint) {
    if (layer) updater(layer)->setPaint(reinterpret_cast<android::Paint*>(paint));
}
void set_transform(JNIEnv*, jclass, jlong layer, jlong matrix) { updater(layer)->setTransform(reinterpret_cast<SkMatrix*>(matrix)); }
void set_surface_texture(JNIEnv* env, jclass, jlong layer, jobject surface_texture) {
    updater(layer)->setSurfaceTexture(AutoTextureRelease(ASurfaceTexture_fromSurfaceTexture(env, surface_texture), &ASurfaceTexture_release));
}
void update_surface_texture(JNIEnv*, jclass, jlong layer) { updater(layer)->updateTexImage(); }
const JNINativeMethod methods[] = {
        MAKE_JNI_NATIVE_METHOD("nPrepare", "(JIIZ)Z", prepare),
        MAKE_JNI_NATIVE_METHOD("nSetLayerPaint", "(JJ)V", set_paint),
        MAKE_JNI_NATIVE_METHOD("nSetTransform", "(JJ)V", set_transform),
        MAKE_JNI_NATIVE_METHOD("nSetSurfaceTexture", "(JLandroid/graphics/SurfaceTexture;)V", set_surface_texture),
        MAKE_JNI_NATIVE_METHOD("nUpdateSurfaceTexture", "(J)V", update_surface_texture),
};
}  // namespace

bool AndroDosRegisterTextureLayer(JNIEnv* env) {
    jclass type = env->FindClass("android/graphics/TextureLayer");
    if (!type) return false;
    const bool bound = env->RegisterNatives(type, methods, sizeof(methods) / sizeof(methods[0])) == JNI_OK;
    env->DeleteLocalRef(type);
    return bound && !env->ExceptionCheck();
}
