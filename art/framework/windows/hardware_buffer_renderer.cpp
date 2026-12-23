// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.graphics.HardwareBufferRenderer. A hardware buffer here is memory for
// the processor only (art/windows/java/ndk_buffer.cpp): one that the GPU may
// draw into cannot be allocated, and a frame into any other fails on a device
// too. So the content node is a real one, and every frame ends with
// RenderResult.ERROR_UNKNOWN and no fence.
#include <jni.h>
#include <nativehelper/ScopedLocalRef.h>
#include <nativehelper/jni_macros.h>
#include "RenderNode.h"

namespace {
using android::uirenderer::RenderNode;
jclass renderer_class = nullptr;
jmethodID render_callback = nullptr;

jlong create_root(JNIEnv*, jobject) {
    auto* node = new RenderNode();
    node->incStrong(nullptr);
    node->setName("RootRenderNode");
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(node));
}
// Ends its animators, of which it has none; the Java RenderNode that adopted it drops the reference.
void destroy_root(JNIEnv*, jobject, jlong) {}
struct Renderer {};
jlong create(JNIEnv*, jobject, jobject, jlong) { return static_cast<jlong>(reinterpret_cast<uintptr_t>(new Renderer)); }
void destroy(void* renderer) { delete static_cast<Renderer*>(renderer); }
jlong finalizer(JNIEnv*, jobject) { return static_cast<jlong>(reinterpret_cast<uintptr_t>(&destroy)); }
jint render(JNIEnv* env, jobject, jlong, jint, jint, jint, jlong, jobject consumer) {
    if (consumer) env->CallStaticVoidMethod(renderer_class, render_callback, consumer, jint{-1}, jint{1});  // no fence, ERROR_UNKNOWN
    return 0;
}
void light_geometry(JNIEnv*, jobject, jlong, jfloat, jfloat, jfloat, jfloat) {}
void light_alpha(JNIEnv*, jobject, jlong, jfloat, jfloat) {}

const JNINativeMethod methods[] = {
    MAKE_JNI_NATIVE_METHOD("nCreateHardwareBufferRenderer", "(Landroid/hardware/HardwareBuffer;J)J", create),
    MAKE_JNI_NATIVE_METHOD("nRender", "(JIIIJLjava/util/function/Consumer;)I", render),
    MAKE_JNI_NATIVE_METHOD("nCreateRootRenderNode", "()J", create_root),
    MAKE_JNI_NATIVE_METHOD("nSetLightGeometry", "(JFFFF)V", light_geometry),
    MAKE_JNI_NATIVE_METHOD("nSetLightAlpha", "(JFF)V", light_alpha),
    MAKE_JNI_NATIVE_METHOD("nGetFinalizer", "()J", finalizer),
    MAKE_JNI_NATIVE_METHOD("nDestroyRootRenderNode", "(J)V", destroy_root),
};
}  // namespace

bool AndroDosRegisterHardwareBufferRenderer(JNIEnv* env) {
    ScopedLocalRef<jclass> type(env, env->FindClass("android/graphics/HardwareBufferRenderer"));
    if (!type.get() || env->RegisterNatives(type.get(), methods, sizeof(methods) / sizeof(methods[0])) != JNI_OK) return false;
    renderer_class = static_cast<jclass>(env->NewGlobalRef(type.get()));
    render_callback = env->GetStaticMethodID(type.get(), "invokeRenderCallback", "(Ljava/util/function/Consumer;II)V");
    return renderer_class && render_callback && !env->ExceptionCheck();
}
