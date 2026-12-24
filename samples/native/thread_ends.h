// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Threads of the app's own that are attached to Java and end: detached by a key's destructor, as most
// libraries do, or not at all, as Waze's do (a device lets such a thread go). thread_ends() is right with "".
#pragma once
#include <jni.h>
#include <pthread.h>
#include <stdio.h>

static JavaVM* te_vm;
static pthread_key_t te_key;
static int te_attached, te_detached;

#ifdef __cplusplus
#define TE_ATTACH(env) te_vm->AttachCurrentThread(env, NULL)
#define TE_DETACH() te_vm->DetachCurrentThread()
#define TE_USE(env) env->DeleteLocalRef(env->NewStringUTF("used"))
#else
#define TE_ATTACH(env) (*te_vm)->AttachCurrentThread(te_vm, (void*)env, NULL)
#define TE_DETACH() (*te_vm)->DetachCurrentThread(te_vm)
#define TE_USE(env) (*env)->DeleteLocalRef(env, (*env)->NewStringUTF(env, "used"))
#endif

static void te_leave(void* value) {
    (void)value;
    if (TE_DETACH() == JNI_OK) __atomic_add_fetch(&te_detached, 1, __ATOMIC_SEQ_CST);
}
static void* te_run(void* kind) {
    JNIEnv* env = NULL;
    if (TE_ATTACH(&env) != JNI_OK) return NULL;
    TE_USE(env);
    if (kind) pthread_setspecific(te_key, env);
    __atomic_add_fetch(&te_attached, 1, __ATOMIC_SEQ_CST);
    return NULL;
}
static const char* thread_ends(JavaVM* vm) {
    static char text[120];
    te_vm = vm;
    te_attached = te_detached = 0;
    if (pthread_key_create(&te_key, te_leave)) return "pthread_key_create";
    for (int i = 0; i < 12; ++i) {
        pthread_t thread;
        const int error = pthread_create(&thread, NULL, te_run, i % 2 ? &te_key : NULL);
        if (error) { snprintf(text, sizeof text, "pthread_create: %d", error); return text; }
        pthread_join(thread, NULL);
    }
    pthread_key_delete(te_key);
    if (te_attached != 12 || te_detached != 6) { snprintf(text, sizeof text, "attached=%d detached=%d", te_attached, te_detached); return text; }
    return "";
}
