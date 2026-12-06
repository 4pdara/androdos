// SPDX-License-Identifier: Apache-2.0
// com.android.internal.util.VirtualRefBasePtr natives, as the original
// core/jni/com_android_internal_util_VirtualRefBasePtr.cpp: Java holders of
// HWUI objects (CanvasProperty, used by RippleDrawable) take and drop strong
// references on the object's VirtualLightRefBase. Registered through the
// nativehelper macros (the Windows SysV-to-Win64 JNI adapter).
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <utils/LightRefBase.h>

namespace {
void inc_strong(JNIEnv*,jclass,jlong pointer){reinterpret_cast<android::VirtualLightRefBase*>(pointer)->incStrong(nullptr);}
void dec_strong(JNIEnv*,jclass,jlong pointer){reinterpret_cast<android::VirtualLightRefBase*>(pointer)->decStrong(nullptr);}
JNINativeMethod methods[]={
    MAKE_JNI_NATIVE_METHOD("nIncStrong","(J)V",inc_strong),
    MAKE_JNI_NATIVE_METHOD("nDecStrong","(J)V",dec_strong)
};
}
bool AndroDosRegisterVirtualRefBasePtr(JNIEnv* env) {
    auto type=env->FindClass("com/android/internal/util/VirtualRefBasePtr");if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,2)==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
