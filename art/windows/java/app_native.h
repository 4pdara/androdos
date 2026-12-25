// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What app_native.cpp (the app ELF loader and libandroid.so) shares with
// NativeActivity's natives (framework_native_activity.cpp). Functions named
// here follow the Windows convention; code pointers of the app are System V.
#pragma once
#include <jni.h>
#include <cstddef>
#include <cstdint>
struct ANativeWindow;
// The ALooper functions, for engine descriptors in the app's Looper.
int AndroDosAppLooperAddFd(void* looper,int fd,int ident,int events,void* callback,void* data);
int AndroDosAppLooperRemoveFd(void* looper,int fd);
void* AndroDosAppLooper();  // ALooper_forThread, over the thread's Java MessageQueue when it has one
// The JNIEnv behind the System V one the app's code passes (or env itself).
JNIEnv* AndroDosAppRealEnv(JNIEnv* env);
// AAssetManager_fromJava, and ANativeWindow_fromSurface (an acquired window).
void* AndroDosAppAssetManager(JNIEnv* env,jobject manager);
ANativeWindow* AndroDosAppWindowFromSurface(JNIEnv* env,jobject surface);
void AndroDosAppWindowRelease(ANativeWindow* window);
void AndroDosAppWindowSize(ANativeWindow* window,int32_t* width,int32_t* height);
bool AndroDosAppWindowIsSurface(JNIEnv* env,ANativeWindow* window,jobject surface);
// free() of the C library the app's code uses.
void AndroDosAppFree(void* memory);
// A function of that C library (System V), or null; and its errno, for the calling thread. In a 32-bit
// app it is called through its signature (guest_arm32.hpp); without one the guest's address is given.
void* AndroDosAppLibcSymbol(const char* name,const char* signature=nullptr);
void AndroDosAppSetErrno(int error);
// The System V entry points of ANativeActivity_*, AInputQueue_*, AInputEvent_*,
// AKeyEvent_*, AMotionEvent_* and ASensor*, or null (framework_native_activity.cpp).
void* AndroDosNativeActivitySymbol(const char* name);
// 32-bit apps: the host's ANativeActivity behind the one the library holds, and a value of JNI as the
// library sees it (jni_arm32.inc).
void* AndroDosActivityOfGuest(uint32_t activity);
struct AndroDosGuestJni {uint32_t vm,env,object;};
AndroDosGuestJni AndroDosGuestJniOf(JavaVM* vm,JNIEnv* env,jobject global);
void AndroDosGuestJniForget(JNIEnv* env,uint32_t object);
