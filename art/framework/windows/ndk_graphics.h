// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The NDK functions the resource module gives apps' ELF libraries
// (ndk_graphics.cpp): System V entry points by name, or null.
#pragma once
#include <jni.h>
#include <cstdint>
#define SYSV __attribute__((sysv_abi))
extern "C" __declspec(dllexport) void* AndroDosNdkGraphicsSymbol(const char* name);
// surface_texture.cpp: ASurfaceTexture_* and ANativeWindow_toSurface.
void* AndroDosNdkSurfaceSymbol(const char* name);
// libmediandk.so's: ndk_image_reader.cpp, and mediacodec/jni/ndk_media.cpp for all but images.
extern "C" __declspec(dllexport) void* AndroDosNdkMediaLibrarySymbol(const char* name);
void* AndroDosNdkMediaSymbol(const char* name);
JavaVM* AndroDosResourceJavaVm();  // resource_runtime.cpp
// A Linux system call on the descriptors of the app's native code: its result
// or -errno; null without the VM's module.
using AndroDosAppSystemCallFunction = int64_t (*)(int64_t number, int64_t a, int64_t b, int64_t c, int64_t d);
AndroDosAppSystemCallFunction AndroDosAppSystemCall();
