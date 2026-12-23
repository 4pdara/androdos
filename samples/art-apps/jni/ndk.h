// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A native method of Ndk.java, and its answer when something is wrong.
#pragma once
#include <jni.h>
#include <stdio.h>
#define CHECK(name) JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_##name(JNIEnv* env,jclass c)
#define FAIL(...) do{char text[256];snprintf(text,sizeof text,__VA_ARGS__);return (*env)->NewStringUTF(env,text);}while(0)
