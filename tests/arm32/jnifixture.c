// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// JNI as a 32-bit ARM library uses it (art/windows/java/jni_arm32.inc). tests/arm32/jni_check.cpp calls
// these functions with a small Java of its own; every step adds a line, and the lines are compared there.
#include <jni.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char text[8192];
static void say(const char* format, ...) {
    const size_t at = strlen(text);
    va_list list;
    va_start(list, format);
    vsnprintf(text + at, sizeof text - at, format, list);
    va_end(list);
    strncat(text, "\n", sizeof text - strlen(text) - 1);
}
static JavaVM* machine;
static const char* chars(JNIEnv* env, jobject string) {
    static char kept[512];
    const char* c = (*env)->GetStringUTFChars(env, string, NULL);
    snprintf(kept, sizeof kept, "%s", c);
    (*env)->ReleaseStringUTFChars(env, string, c);
    return kept;
}

// (IJFDBSCZLjava/lang/String;J)D, registered
static jdouble registered(JNIEnv* env, jclass type, jint i, jlong j, jfloat f, jdouble d, jbyte b, jshort s, jchar c, jboolean z, jstring t, jlong last) {
    say("registered %d %lld %g %g %d %d %d %d %s %lld class=%d", i, (long long)j, f, d, b, s, c, z, chars(env, t), (long long)last, type != NULL);
    return d * 2;
}
JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void* reserved) {
    JNIEnv* env = NULL;
    machine = vm;
    if ((*vm)->GetEnv(vm, (void**)&env, JNI_VERSION_1_6) != JNI_OK || reserved) return JNI_ERR;
    const JNINativeMethod methods[] = {{"registered", "(IJFDBSCZLjava/lang/String;J)D", (void*)registered}};
    jclass type = (*env)->FindClass(env, "test/Test");
    return (*env)->RegisterNatives(env, type, methods, 1) == JNI_OK ? JNI_VERSION_1_6 : JNI_ERR;
}
static jobject by_list(JNIEnv* env, jclass c, jmethodID m, ...) {
    va_list list;
    va_start(list, m);
    jobject r = (*env)->CallStaticObjectMethodV(env, c, m, list);
    va_end(list);
    return r;
}
JNIEXPORT jstring Java_test_Test_calls(JNIEnv* env, jobject self, jstring given) {
    jclass c = (*env)->GetObjectClass(env, self);
    say("given %s, length %d", chars(env, given), (*env)->GetStringUTFLength(env, given));
    // Every kind of argument, in the three forms.
    jmethodID join = (*env)->GetStaticMethodID(env, c, "join", "(IJLjava/lang/String;FDZBCSJ)Ljava/lang/String;");
    say("variadic %s", chars(env, (*env)->CallStaticObjectMethod(env, c, join, -7, 1LL << 40, given, 1.5f, 2.25, JNI_TRUE, -3, 0x5d0, -300, -5LL)));
    say("list %s", chars(env, by_list(env, c, join, -7, 1LL << 40, given, 1.5f, 2.25, JNI_TRUE, -3, 0x5d0, -300, -5LL)));
    const jvalue values[] = {{.i = -7}, {.j = 1LL << 40}, {.l = given}, {.f = 1.5f}, {.d = 2.25}, {.z = JNI_TRUE}, {.b = -3}, {.c = 0x5d0}, {.s = -300}, {.j = -5}};
    say("array %s", chars(env, (*env)->CallStaticObjectMethodA(env, c, join, values)));
    jmethodID back = (*env)->GetMethodID(env, c, "back", "(JD)J");
    say("long %lld", (long long)(*env)->CallLongMethod(env, self, back, 0x123456789abcLL, 3.0));
    say("nonvirtual %lld", (long long)(*env)->CallNonvirtualLongMethod(env, self, c, back, 0x123456789abcLL, 3.0));
    say("double %g float %g", (*env)->CallDoubleMethod(env, self, (*env)->GetMethodID(env, c, "half", "(D)D"), 5.0), (*env)->CallFloatMethod(env, self, (*env)->GetMethodID(env, c, "third", "(F)F"), 6.0f));
    say("small %d %d %d %d", (*env)->CallBooleanMethod(env, self, (*env)->GetMethodID(env, c, "yes", "()Z")), (*env)->CallByteMethod(env, self, (*env)->GetMethodID(env, c, "low", "()B")),
        (*env)->CallCharMethod(env, self, (*env)->GetMethodID(env, c, "wide", "()C")), (*env)->CallShortMethod(env, self, (*env)->GetMethodID(env, c, "short", "()S")));
    // Fields.
    jfieldID l = (*env)->GetFieldID(env, c, "l", "J"), d = (*env)->GetFieldID(env, c, "d", "D"), f = (*env)->GetFieldID(env, c, "f", "F"), o = (*env)->GetFieldID(env, c, "o", "Ljava/lang/Object;");
    (*env)->SetLongField(env, self, l, -(1LL << 50)); (*env)->SetDoubleField(env, self, d, 0.125); (*env)->SetFloatField(env, self, f, -0.5f); (*env)->SetObjectField(env, self, o, given);
    say("fields %lld %g %g %d", (long long)(*env)->GetLongField(env, self, l), (*env)->GetDoubleField(env, self, d), (*env)->GetFloatField(env, self, f), (*env)->IsSameObject(env, (*env)->GetObjectField(env, self, o), given));
    // Strings and arrays.
    const jchar* wide = (*env)->GetStringChars(env, given, NULL);
    say("wide %d %d %d", wide[0], wide[1], (*env)->GetStringLength(env, given));
    (*env)->ReleaseStringChars(env, given, wide);
    jintArray ints = (*env)->NewIntArray(env, 5);
    const jint start[] = {1, 2, 3, 4, 5};
    (*env)->SetIntArrayRegion(env, ints, 0, 5, start);
    jboolean copied = 7;
    jint* e = (*env)->GetIntArrayElements(env, ints, &copied);
    e[0] = 100; (*env)->ReleaseIntArrayElements(env, ints, e, JNI_COMMIT);
    e[1] = 200; (*env)->ReleaseIntArrayElements(env, ints, e, 0);
    e = (*env)->GetPrimitiveArrayCritical(env, ints, NULL);
    e[2] = 300; (*env)->ReleasePrimitiveArrayCritical(env, ints, e, JNI_ABORT);
    jint out[5];
    (*env)->GetIntArrayRegion(env, ints, 0, 5, out);
    say("ints %d %d %d %d %d copied=%d", out[0], out[1], out[2], out[3], out[4], copied);
    jobjectArray objects = (*env)->NewObjectArray(env, 2, c, given);
    (*env)->SetObjectArrayElement(env, objects, 1, NULL);
    say("objects %d %d %d", (*env)->GetArrayLength(env, objects), (*env)->IsSameObject(env, (*env)->GetObjectArrayElement(env, objects, 0), given), (*env)->GetObjectArrayElement(env, objects, 1) == NULL);
    // References: many local ones, a frame, global and weak ones.
    for (int i = 0; i < 5000; ++i) (*env)->DeleteLocalRef(env, (*env)->NewLocalRef(env, given));
    (*env)->PushLocalFrame(env, 16);
    for (int i = 0; i < 100; ++i) (*env)->NewLocalRef(env, self);
    jobject kept = (*env)->PopLocalFrame(env, (*env)->NewLocalRef(env, given));
    say("kept %s", chars(env, kept));
    jobject global = (*env)->NewGlobalRef(env, given), weak = (*env)->NewWeakGlobalRef(env, given);
    say("types %d %d %d same=%d%d null=%d", (*env)->GetObjectRefType(env, given), (*env)->GetObjectRefType(env, global), (*env)->GetObjectRefType(env, weak),
        (*env)->IsSameObject(env, global, given), (*env)->IsSameObject(env, weak, global), (*env)->IsSameObject(env, NULL, given));
    (*env)->DeleteGlobalRef(env, global); (*env)->DeleteWeakGlobalRef(env, weak);
    // Exceptions, buffers and the machine.
    (*env)->ThrowNew(env, c, "thrown");
    say("thrown %d %d", (*env)->ExceptionCheck(env), (*env)->ExceptionOccurred(env) != NULL);
    (*env)->ExceptionClear(env);
    void* memory = malloc(64);
    jobject buffer = (*env)->NewDirectByteBuffer(env, memory, 64);
    say("buffer %d %lld", (*env)->GetDirectBufferAddress(env, buffer) == memory, (long long)(*env)->GetDirectBufferCapacity(env, buffer));
    free(memory);
    JavaVM* vm = NULL;
    JNIEnv* again = NULL;
    say("machine %d %d %d", (*env)->GetJavaVM(env, &vm), vm == machine, (*vm)->AttachCurrentThread(vm, &again, NULL) == JNI_OK && again == env);
    // Java calls the registered method in the middle of this one; its references do not disturb ours.
    say("nested %g", (*env)->CallDoubleMethod(env, self, (*env)->GetMethodID(env, c, "nested", "()D")));
    say("still %s", chars(env, given));
    return (*env)->NewStringUTF(env, text);
}
