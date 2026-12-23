// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.window.InputTransferToken (SurfaceControlViewHost, the token of an
// embedded window): core/jni android_window_InputTransferToken.cpp and
// libs/gui InputTransferToken.h, a counted holder of one binder, over the Java
// Binder and Parcel of this process.
#include <jni.h>
#include <nativehelper/ScopedLocalRef.h>
#include <nativehelper/jni_macros.h>
#include <new>

namespace {
JavaVM* token_vm = nullptr;
jclass binder_class = nullptr;
jmethodID binder_constructor = nullptr, write_binder = nullptr, read_binder = nullptr;

struct Token { jobject binder; jint hash; };
Token* of(jlong token) { return reinterpret_cast<Token*>(token); }

jlong make(JNIEnv* env, jobject binder) {
    if (!binder) return 0;
    ScopedLocalRef<jclass> system(env, env->FindClass("java/lang/System"));
    const jmethodID identity = system.get() ? env->GetStaticMethodID(system.get(), "identityHashCode", "(Ljava/lang/Object;)I") : nullptr;
    if (!identity) return 0;
    auto* token = new (std::nothrow) Token{env->NewGlobalRef(binder), env->CallStaticIntMethod(system.get(), identity, binder)};
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(token));
}
jlong create(JNIEnv* env, jobject) {
    ScopedLocalRef<jobject> binder(env, env->NewObject(binder_class, binder_constructor));
    return make(env, binder.get());
}
jlong create_from(JNIEnv* env, jobject, jobject binder) { return make(env, binder); }
void write_token(JNIEnv* env, jobject, jlong token, jobject parcel) {
    if (parcel) env->CallVoidMethod(parcel, write_binder, of(token)->binder);
}
jlong read_token(JNIEnv* env, jobject, jobject parcel) {
    ScopedLocalRef<jobject> binder(env, parcel ? env->CallObjectMethod(parcel, read_binder) : nullptr);
    return env->ExceptionCheck() ? 0 : make(env, binder.get());
}
jobject binder_of(JNIEnv* env, jobject, jlong token) { return env->NewLocalRef(of(token)->binder); }
// hashCode() of the Java token: one number for one binder.
jlong binder_ref(JNIEnv*, jobject, jlong token) { return of(token)->hash; }
jboolean equal(JNIEnv* env, jobject, jlong first, jlong second) {
    return first && second && env->IsSameObject(of(first)->binder, of(second)->binder);
}
void release(void* token) {
    JNIEnv* env = nullptr;
    if (token_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) env->DeleteGlobalRef(static_cast<Token*>(token)->binder);
    delete static_cast<Token*>(token);
}
jlong finalizer(JNIEnv*, jobject) { return static_cast<jlong>(reinterpret_cast<uintptr_t>(&release)); }

const JNINativeMethod methods[] = {
    MAKE_JNI_NATIVE_METHOD("nativeCreate", "()J", create),
    MAKE_JNI_NATIVE_METHOD("nativeCreate", "(Landroid/os/IBinder;)J", create_from),
    MAKE_JNI_NATIVE_METHOD("nativeWriteToParcel", "(JLandroid/os/Parcel;)V", write_token),
    MAKE_JNI_NATIVE_METHOD("nativeReadFromParcel", "(Landroid/os/Parcel;)J", read_token),
    MAKE_JNI_NATIVE_METHOD("nativeGetBinderToken", "(J)Landroid/os/IBinder;", binder_of),
    MAKE_JNI_NATIVE_METHOD("nativeGetBinderTokenRef", "(J)J", binder_ref),
    MAKE_JNI_NATIVE_METHOD("nativeGetNativeInputTransferTokenFinalizer", "()J", finalizer),
    MAKE_JNI_NATIVE_METHOD("nativeEquals", "(JJ)Z", equal),
};
}  // namespace

bool AndroDosRegisterInputTransferToken(JNIEnv* env) {
    if (env->GetJavaVM(&token_vm) != JNI_OK) return false;
    ScopedLocalRef<jclass> type(env, env->FindClass("android/window/InputTransferToken"));
    if (!type.get() || env->RegisterNatives(type.get(), methods, sizeof(methods) / sizeof(methods[0])) != JNI_OK) return false;
    ScopedLocalRef<jclass> binder(env, env->FindClass("android/os/Binder")), parcel(env, env->FindClass("android/os/Parcel"));
    if (!binder.get() || !parcel.get()) return false;
    binder_class = static_cast<jclass>(env->NewGlobalRef(binder.get()));
    binder_constructor = env->GetMethodID(binder.get(), "<init>", "()V");
    write_binder = env->GetMethodID(parcel.get(), "writeStrongBinder", "(Landroid/os/IBinder;)V");
    read_binder = env->GetMethodID(parcel.get(), "readStrongBinder", "()Landroid/os/IBinder;");
    return binder_class && binder_constructor && write_binder && read_binder && !env->ExceptionCheck();
}
