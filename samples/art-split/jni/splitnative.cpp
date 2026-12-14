// SPDX-License-Identifier: Apache-2.0
// The split fixture's JNI library (art/framework/SPLIT-APK.md). Only the
// x86_64 ABI split (split_config.x86_64.apk) carries it, as Google Play
// delivers native code; the base APK has none. JNI_OnLoad registers both
// natives through libnativehelper's MAKE_JNI_NATIVE_METHOD (signatures
// checked at compile time), never by exported Java_ names.
#include <jni.h>
#include <nativehelper/jni_macros.h>

namespace {

// A value only this library computes: the sum of 1..n.
jint nativeSum(JNIEnv*, jclass, jint n) {
    jint sum = 0;
    for (jint i = 1; i <= n; ++i) sum += i;
    return sum;
}

jstring nativeName(JNIEnv* env, jclass) {
    return env->NewStringUTF("libsplitnative x86_64");
}

const JNINativeMethod kMethods[] = {
    MAKE_JNI_NATIVE_METHOD("nativeSum", "(I)I", nativeSum),
    MAKE_JNI_NATIVE_METHOD("nativeName", "()Ljava/lang/String;", nativeName),
};

}  // namespace

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    jclass bridge = env->FindClass("com/androdos/splitfixture/NativeBridge");
    if (bridge == nullptr) return JNI_ERR;
    if (env->RegisterNatives(bridge, kMethods, sizeof(kMethods) / sizeof(kMethods[0])) != JNI_OK) return JNI_ERR;
    env->DeleteLocalRef(bridge);
    return JNI_VERSION_1_6;
}
