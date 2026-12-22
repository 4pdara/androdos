// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Calls the NDK's system libraries as real apps' native code does; each check returns null, or
// what was wrong (Ndk.java).
#include <android/trace.h>
#include <dlfcn.h>
#include <jni.h>
#include <stdio.h>
#define CHECK(name) JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_##name(JNIEnv* env,jclass c)
#define FAIL(...) do{char text[256];snprintf(text,sizeof text,__VA_ARGS__);return (*env)->NewStringUTF(env,text);}while(0)

// YouTube's network library starts a section as it loads. Nobody records a trace here.
CHECK(trace) {
    (void)c;
    if(ATrace_isEnabled())FAIL("tracing is on");
    ATrace_beginSection("section");ATrace_setCounter("counter",7);
    ATrace_beginAsyncSection("async",1);ATrace_endAsyncSection("async",1);
    ATrace_endSection();
    void* android=dlopen("libandroid.so",RTLD_NOW);
    if(!android)FAIL("dlopen: %s",dlerror());
    if(dlsym(android,"ATrace_isEnabled")!=(void*)&ATrace_isEnabled)FAIL("dlsym gives another function");
    if(dlsym(android,"ATrace_noSuchFunction"))FAIL("dlsym gives a function that does not exist");
    return NULL;
}
